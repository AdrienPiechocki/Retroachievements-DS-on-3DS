/*
    RA Sync: the network half of nds-bootstrap-ra, run from the 3DS side instead of at game boot.

    1. sends what sd:/ra_unlocks.txt holds;
    2. fetches the achievement set of every ROM in sd:/roms/nds into the per-game cache the launcher
       reads with sync=0.

    The queue format, the signature, the ROM hash, the config file and the set parser are the fork's
    own sources, compiled unchanged.
*/
#include <ctype.h>
#include <dirent.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <curl/curl.h>
#ifdef __3DS__
#include <3ds.h>
#define ROOT "sdmc:"
#else
#define ROOT "sd"
#endif

#include "ra_wifi.h"
#include "locations.h"
#include "rc_runtime_types.h"

#ifndef API
#define API "https://retroachievements.org"
#endif
#define APP_DIR    ROOT "/3ds/ra-sync"
#define CFG        ROOT "/_nds/nds-bootstrap/ra.cfg"
#define CACHE_DIR  ROOT "/_nds/nds-bootstrap/ra"
#define QUEUE      ROOT "/ra_unlocks.txt"
#define QUEUE_BAK  ROOT "/ra_unlocks.bak"
#define ROM_DIR    ROOT "/roms/nds"
#define BLOCK_MAX  0x7FFFF   /* la liste entière, avant le choix */
#define SKIP_MAX   200

static CURL* curl;
static char  user[40], userEncoded[120], token[64];
static char  body[16384];
static size_t bodyLength;

static void show(void) {
#ifdef __3DS__
	gfxFlushBuffers();
	gfxSwapBuffers();
	gspWaitForVBlank();
#else
	fflush(stdout);
#endif
}

static size_t toBody(char* data, size_t size, size_t count, void* unused) {
	const size_t n = size * count;
	(void)unused;
	/* The replies read through this are small; anything past the buffer is not needed. */
	const size_t room = sizeof(body) - 1 - bodyLength;
	memcpy(body + bodyLength, data, n < room ? n : room);
	bodyLength += n < room ? n : room;
	body[bodyLength] = 0;
	return n;
}

static size_t toPatch(char* data, size_t size, size_t count, void* patch) {
	raPatchFeed(patch, data, (int)(size * count));
	return size * count;
}

/* The URL carries a password or a token, so it is never printed. */
static bool get(const char* query, curl_write_callback sink, void* context) {
	char url[640];
	CURLcode result;

	snprintf(url, sizeof(url), API "/dorequest.php?%s", query);
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, sink);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, context);
	bodyLength = 0;
	body[0] = 0;
	result = curl_easy_perform(curl);
	if (result != CURLE_OK) {
		printf("  reseau : %s\n", curl_easy_strerror(result));
		return false;
	}
	return true;
}

static bool call(const char* query) {
	return get(query, toBody, 0);
}

static bool login(const raConfig* config) {
	char name[120], password[220], query[400];

	if (!raNetUrlEncode(config->username, name, sizeof(name))
	 || !raNetUrlEncode(config->password, password, sizeof(password))) {
		return false;
	}
	snprintf(query, sizeof(query), "r=login&u=%s&p=%s", name, password);
	if (!call(query)) {
		return false;
	}
	if (!raNetJsonString(body, "Token", token, sizeof(token))) {
		printf("Connexion refusee : verifie ra.cfg\n");
		return false;
	}
	/* The signature is over the account's own spelling of the name. */
	if (!raNetJsonString(body, "User", user, sizeof(user))) {
		snprintf(user, sizeof(user), "%s", config->username);
	}
	return raNetUrlEncode(user, userEncoded, sizeof(userEncoded));
}

static bool writeFile(const char* path, const char* data, size_t length) {
	FILE* f = fopen(path, "wb");
	bool ok;

	if (!f) {
		return false;
	}
	ok = fwrite(data, 1, length, f) == length;
	return (fclose(f) == 0) && ok;
}

/*
    Les jeux à ne plus interroger : inconnus de RetroAchievements, sans succès, ou dont tous les
    succès sont passés. Une ligne « taille<TAB>hash<TAB>nom » ; hash « - » quand il n'y a pas de
    liste. R maintenu au lancement oublie ce fichier.
*/
#define SKIP_FILE CACHE_DIR "/skip.txt"

static bool isSettled(const char* name, long size) {
	char line[700];
	bool found = false;
	FILE* f = fopen(SKIP_FILE, "r");

	if (!f) {
		return false;
	}
	while (!found && fgets(line, sizeof(line), f)) {
		long was = 0;
		char hash[33], cache[160];
		int at = 0;

		line[strcspn(line, "\r\n")] = 0;
		if (sscanf(line, "%ld\t%32[^\t]\t%n", &was, hash, &at) != 2 || !at
		 || was != size || strcmp(line + at, name)) {
			continue;
		}
		snprintf(cache, sizeof(cache), CACHE_DIR "/%s.txt", hash);
		found = !strcmp(hash, "-") || !access(cache, F_OK);
	}
	fclose(f);
	return found;
}

static void settle(const char* name, long size, const char* hash) {
	FILE* f = fopen(SKIP_FILE, "a");

	if (f) {
		fprintf(f, "%ld\t%s\t%s\n", size, hash, name);
		fclose(f);
	}
}

/*
    Un succès envoyé devient « obtenu » (#!id, sans condition) dans les listes gardées : un jeu qui
    n'est plus interrogé ne doit pas continuer à le tester.
*/
static void markEarned(u32 id) {
	static char text[BLOCK_MAX + 1];
	DIR* dir = opendir(CACHE_DIR);
	struct dirent* entry;
	char key[16];
	const size_t keyLength = (size_t)snprintf(key, sizeof(key), "%lu:", (unsigned long)id);

	while (dir && (entry = readdir(dir))) {
		const size_t length = strlen(entry->d_name);
		char path[400];
		char* at;
		char* tab;
		size_t got;
		FILE* f;

		if (length != 36 || strcmp(entry->d_name + 32, ".txt")) {
			continue;
		}
		snprintf(path, sizeof(path), CACHE_DIR "/%s", entry->d_name);
		if (!(f = fopen(path, "rb"))) {
			continue;
		}
		got = fread(text, 1, BLOCK_MAX, f);
		fclose(f);
		text[got] = 0;
		for (at = text; at && strncmp(at, key, keyLength); at = strchr(at, '\n'), at = at ? at + 1 : NULL) {
		}
		if (!at) {
			continue;
		}
		tab = at + strcspn(at, "\t\n");
		/* « #!id » est plus court que « id:condition » : la ligne ne fait que raccourcir. */
		if ((size_t)(tab - at) < keyLength + 1) {
			continue;
		}
		memmove(at + 2, at, keyLength - 1);
		at[0] = '#';
		at[1] = '!';
		memmove(at + 2 + keyLength - 1, tab, (size_t)(text + got - tab));
		got -= (size_t)(tab - (at + 2 + keyLength - 1));
		writeFile(path, text, got);
	}
	if (dir) {
		closedir(dir);
	}
}

/* True when the server answered about this unlock, whatever it said. */
static bool award(u32 id, u32 when, int hardcore) {
	char query[400], signature[40], offset[24] = "";
	u32 seconds = 0;
	const u32 now = (u32)time(NULL);

	if (when && now >= when && now - when <= 365u * 24u * 60u * 60u) {
		seconds = now - when;
	}
	if (seconds) {
		snprintf(offset, sizeof(offset), "&o=%lu", (unsigned long)seconds);
	}
	raQueueSign(id, user, hardcore, seconds, signature);
	snprintf(query, sizeof(query), "r=awardachievement&u=%s&t=%s&a=%lu&h=%d%s&v=%s",
	         userEncoded, token, (unsigned long)id, hardcore, offset, signature);
	if (!call(query) || !strstr(body, "\"Success\"")) {
		return false;
	}
	if (raNetJsonTrue(body, "Success")) {
		printf("  %lu : envoye\n", (unsigned long)id);
		markEarned(id);
	} else {
		char error[120] = "";
		raNetJsonString(body, "Error", error, sizeof(error));
		printf("  %lu : refuse. %s\n", (unsigned long)id, error);
		if (strstr(error, "already")) {
			markEarned(id);
		}
	}
	return true;
}

static void sendQueue(void) {
	static char    file[RA_QUEUE_BYTES];
	static raQueue q;
	int    keep[RA_QUEUE_MAX], kept = 0, i;
	size_t got = 0;
	FILE*  f = fopen(QUEUE, "rb");

	if (f) {
		got = fread(file, 1, sizeof(file), f);
		fclose(f);
	}
	memset(&q, 0, sizeof(q));
	raQueueScan(&q, file, (int)got);
	printf("Succes a envoyer : %d\n", q.count);
	show();

	if (q.count) {
		writeFile(QUEUE_BAK, file, got);
		for (i = 0; i < q.count; i++) {
			if (!award(q.ids[i], q.times[i], q.hardcore[i])) {
				keep[kept++] = i;
			}
			show();
		}
		if (raQueuePack(&q, keep, kept, file, sizeof(file)) < 0 || !writeFile(QUEUE, file, sizeof(file))) {
			printf("File non reecrite (copie : ra_unlocks.bak)\n");
		}
		if (kept) {
			printf("%d pas parti(s), garde(s)\n", kept);
		}
	} else if (got != sizeof(file)) {
		/* The game can only write into a file that already has its full length. */
		memset(file, 0, sizeof(file));
		writeFile(QUEUE, file, sizeof(file));
	}
}

static u32 noDate(u32 id) {
	(void)id;
	return 0;
}

/*
    Une liste trop grande pour la mémoire rapide du jeu : le joueur choisit les succès suivis. Le
    choix est gardé dans <hash>.sel. Le résultat tient toujours dans RA_TEXT_MAX et RA_PICK_LINES.
*/
#define RA_TEXT_MAX   CARDENGINEI_ARM9_RA_DEFS_TEXT_MAX
#define RA_PICK_LINES 200   /* RA_DEFS_MAX_LINES du cardengine ; le menu en jeu en liste 128 */
/*
    Mémoire de calcul des succès : la fenêtre en offre environ 134 Ko. rcheevos demande en plus, le
    temps d'analyser une condition, une marge (CARDENGINEI_ARM9_RA_PARSE_NEED), les plus longues d'abord.
*/
#define RA_MEM_MAX    (128 * 1024)

typedef struct {
	const char* line;   /* dans le bloc, sans le saut de ligne */
	u32 length;         /* place prise dans la liste du jeu, saut de ligne compris */
	u32 whole;          /* la ligne reçue, avec la description */
	u32 memory, chars;  /* coût rcheevos, longueur de la condition */
	u32 id;
	char earned, on;
} raPick;

static raPick picks[256];
static int    pickCount;
static int    pickShort;        /* la place manque : seuls le numéro et la condition partent */
static u32    pickBytes, pickOn, pickMemory;
static int    pickOrder[256];   /* conditions les plus longues d'abord, comme en jeu */

/* Les succès cochés tiennent-ils en mémoire, chargés dans l'ordre du jeu ? */
static int pickFits(void) {
	u32 used = 0;
	int i;

	for (i = 0; i < pickCount; i++) {
		const raPick* const p = &picks[pickOrder[i]];

		if (!p->on) {
			continue;
		}
		if (used + CARDENGINEI_ARM9_RA_PARSE_NEED(p->chars) > RA_MEM_MAX) {
			return 0;
		}
		used += p->memory;
	}
	return used <= RA_MEM_MAX;
}

static void pickCost(raPick* p) {
	static char condition[RA_PATCH_MEMADDR_MAX];
	const char* at = memchr(p->line, ':', p->whole);
	size_t n = 0;
	int size;

	p->memory = p->chars = 0;
	if (p->earned || !at) {
		return;
	}
	for (at++; at < p->line + p->whole - 1 && *at != '\t' && n + 1 < sizeof(condition); at++) {
		condition[n++] = *at;
	}
	condition[n] = 0;
	size = rc_trigger_size(condition);
	p->chars  = (u32)n;
	p->memory = (size > 0) ? (u32)size : RA_MEM_MAX + 1;   /* illisible : jamais coché */
}

static void pickParse(const char* block, u32 used) {
	u32 at = 0;

	pickCount = 0;
	pickShort = 0;
	pickBytes = pickOn = pickMemory = 0;
	while (at < used && pickCount < 256) {
		raPick* const p = &picks[pickCount];
		u32 end = at;

		while (end < used && block[end] != '\n') {
			end++;
		}
		p->line   = block + at;
		p->whole  = end - at + 1;
		p->length = p->whole;
		p->earned = (block[at] == '#');
		p->id     = (u32)strtoul(block + at + (p->earned ? 2 : 0), NULL, 10);
		p->on     = 0;
		if (end > at) {
			int k = pickCount;

			pickCost(p);
			while (k > 0 && picks[pickOrder[k - 1]].chars < p->chars) {
				pickOrder[k] = pickOrder[k - 1];
				k--;
			}
			pickOrder[k] = pickCount++;
		}
		at = end + 1;
	}
}

/*
    Le succès est validé par son numéro : quand la place manque, le jeu ne reçoit que « id:condition »,
    trois champs vides, et des adresses sans leurs zéros de tête (0xH001c0052 = 0xH1c0052). Titres et
    descriptions restent à l'écran de RA Sync. Renvoie la longueur ; out peut être nul.
*/
static u32 pickCompact(const raPick* p, char* out) {
	const char* at  = p->line;
	const char* end = p->line + p->whole - 1;
	u32 n = 0;

#define PUT(c) do { const char put = (c); if (out) out[n] = put; n++; } while (0)
	while (at < end && *at != '\t') {
		if (at + 2 < end && at[0] == '0' && at[1] == 'x') {
			PUT(*at++);
			PUT(*at++);
			if (*at == ' ' || (isalpha((unsigned char)*at) && !isxdigit((unsigned char)*at))) {
				PUT(*at++);
			}
			while (at + 1 < end && *at == '0' && isxdigit((unsigned char)at[1])) {
				at++;
			}
			continue;
		}
		PUT(*at++);
	}
	PUT('\t');
	PUT('\t');
	PUT('\t');
	PUT('\n');
#undef PUT
	return n;
}

/* Recompte la place en version courte, rien de coché. Les obtenus ne partent plus. */
static void pickShorten(void) {
	int i;

	pickShort = 1;
	for (i = 0; i < pickCount; i++) {
		picks[i].length = pickCompact(&picks[i], NULL);
		picks[i].on     = 0;
	}
	pickBytes = pickOn = pickMemory = 0;
}

static int pickToggle(int i) {
	raPick* const p = &picks[i];

	if (p->on) {
		p->on = 0;
		pickBytes -= p->length;
		pickMemory -= p->memory;
		pickOn--;
		return 1;
	}
	if (p->earned || pickBytes + p->length > RA_TEXT_MAX || pickOn >= RA_PICK_LINES) {
		return 0;
	}
	p->on = 1;
	if (!pickFits()) {
		p->on = 0;
		return 0;
	}
	pickMemory += p->memory;
	pickBytes += p->length;
	pickOn++;
	return 1;
}

/*
    Coche en plus tout ce qui tient, dans l'ordre de la liste (souvent celui du jeu) : un succès trop
    gros pour la place restante est sauté. Ce qui est déjà coché le reste.
*/
static void pickFill(void) {
	int i;

	for (i = 0; i < pickCount; i++) {
		if (!picks[i].on) {
			pickToggle(i);
		}
	}
}

/*
    Le choix précédent, sinon les premiers de la liste qui tiennent. Si un succès choisi a été obtenu
    depuis, sa place revient aux suivants de la liste ; sinon rien n'est ajouté.
*/
static void pickDefaults(const char* path) {
	FILE* f = fopen(path, "r");
	int i;

	if (f) {
		unsigned long id;
		int freed = 0;

		while (fscanf(f, "%lu", &id) == 1) {
			for (i = 0; i < pickCount; i++) {
				if (picks[i].id == id && picks[i].earned) {
					freed = 1;
				} else if (picks[i].id == id && !picks[i].on) {
					pickToggle(i);
				}
			}
		}
		fclose(f);
		if (freed) {
			pickFill();
		}
		return;
	}
	for (i = 0; i < pickCount; i++) {
		pickToggle(i);
	}
}

/* Les cochés d'abord, puis les obtenus tant qu'il reste de la place. */
static u32 pickWrite(char* out) {
	u32 used = 0, lines = 0;
	int pass, i;

	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < pickCount; i++) {
			const raPick* const p = &picks[i];

			if ((pass ? (!p->earned || pickShort) : !p->on)
			 || used + p->length > RA_TEXT_MAX || lines >= RA_PICK_LINES) {
				continue;
			}
			if (pickShort) {
				pickCompact(p, out + used);
			} else {
				memcpy(out + used, p->line, p->length - 1);
				out[used + p->length - 1] = '\n';
			}
			used += p->length;
			lines++;
		}
	}
	return used;
}

#ifdef __3DS__
/* Le champ n (0 = condition, 1 = titre, 2 = points, 3 = description), en ASCII. */
static void pickField(const raPick* p, int n, char* out, size_t size) {
	const char* at = p->line;
	const char* end = p->line + p->whole - 1;
	size_t o = 0;

	while (at < end && n > 0) {
		if (*at++ == '\t') {
			n--;
		}
	}
	for (; at < end && *at != '\t' && o + 1 < size; at++) {
		const unsigned char c = (unsigned char)*at;

		if (c >= 0x80 && c < 0xC0) {
			continue;
		}
		out[o++] = (c < 0x80) ? (char)c : '?';
	}
	out[o] = 0;
}

static PrintConsole topConsole, bottomConsole;

/* Sur l'écran du bas (40 colonnes) : le journal reste affiché en haut. */
static void pickScreen(const char* name) {
	int list[256], n = 0, at = 0, top = 0, full = 0, i;

	for (i = 0; i < pickCount; i++) {
		if (!picks[i].earned) {
			list[n++] = i;
		}
	}
	if (!n) {
		return;
	}
	hidSetRepeatParameters(20, 4);
	printf("  choix sur l'ecran du bas\n");
	consoleSelect(&bottomConsole);
	consoleClear();
	while (aptMainLoop()) {
		char title[48], points[8], text[200];
		u32 down, repeat;

		if (at < top) {
			top = at;
		}
		if (at >= top + 17) {
			top = at - 16;
		}
		printf("\x1b[1;1H%.39s\x1b[K\n", name);
		printf("Suivis %lu/%d Texte %lu/%lu\x1b[K\nMemoire %lu/%dK\x1b[K\n", (unsigned long)pickOn, RA_PICK_LINES,
		       (unsigned long)pickBytes, (unsigned long)RA_TEXT_MAX,
		       (unsigned long)((pickMemory + 1023) / 1024), RA_MEM_MAX / 1024);
		printf("%s\x1b[K\n", !full ? "" : (pickOn >= RA_PICK_LINES)
		       ? "MAXIMUM DE SUCCES : decoche un autre"
		       : (pickBytes + picks[list[at]].length > RA_TEXT_MAX)
		       ? "PLUS DE TEXTE : decoche un autre" : "PLUS DE MEMOIRE : decoche un autre");
		for (i = top; i < top + 17; i++) {
			if (i >= n) {
				printf("\x1b[K\n");
				continue;
			}
			pickField(&picks[list[i]], 1, title, sizeof(title));
			printf("%c[%c] %-27.27s %3lu.%luK\x1b[K\n", i == at ? '>' : ' ', picks[list[i]].on ? 'x' : ' ',
			       title, (unsigned long)(picks[list[i]].memory / 1024),
			       (unsigned long)(picks[list[i]].memory % 1024 * 10 / 1024));
		}
		pickField(&picks[list[at]], 3, text, sizeof(text));
		pickField(&picks[list[at]], 2, points, sizeof(points));
		/* La description change de longueur : ses lignes sont vidées d'abord. */
		for (i = 22; i <= 28; i++) {
			printf("\x1b[%d;1H\x1b[2K", i);
		}
		printf("\x1b[23;1H%s pts - %.150s", points, text);
		printf("\x1b[29;1HA cocher   Y completer   X vider\x1b[30;1H<> page    START valider");
		show();
		do {
			show();
			hidScanInput();
			down   = hidKeysDown();
			repeat = hidKeysDownRepeat();
		} while (!(down & (KEY_A | KEY_X | KEY_Y | KEY_START)) && !(repeat & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT))
		         && aptMainLoop());
		full = 0;
		if (down & KEY_START) {
			break;
		}
		if (down & KEY_A) {
			full = !pickToggle(list[at]);
		}
		if (down & KEY_Y) {
			pickFill();
		}
		if (down & KEY_X) {
			for (i = 0; i < n; i++) {
				if (picks[list[i]].on) {
					pickToggle(list[i]);
				}
			}
		}
		if (repeat & KEY_UP)    at--;
		if (repeat & KEY_DOWN)  at++;
		if (repeat & KEY_LEFT)  at -= 17;
		if (repeat & KEY_RIGHT) at += 17;
		if (at < 0)  at = 0;
		if (at >= n) at = n - 1;
	}
	consoleClear();
	consoleSelect(&topConsole);
}
#endif

/* Réduit block sur place ; renvoie sa nouvelle longueur. */
static u32 pickSet(char* block, const char* hash, const char* name, int choose) {
	static char out[RA_TEXT_MAX + 1];
	char path[160];
	FILE* f;
	u32 length;
	int i;

	snprintf(path, sizeof(path), CACHE_DIR "/%s.sel", hash);
	if (choose) {
		pickDefaults(path);
#ifdef __3DS__
		pickScreen(name);
#endif
	}
	f = choose ? fopen(path, "w") : NULL;
	if (f) {
		for (i = 0; i < pickCount; i++) {
			if (picks[i].on) {
				fprintf(f, "%lu\n", (unsigned long)picks[i].id);
			}
		}
		fclose(f);
	}
	length = pickWrite(out);
	memcpy(block, out, length);
	printf("%.38s\n  %lu succes suivis%s\n", name, (unsigned long)pickOn,
	       choose ? " (ton choix)" : ", en version courte");
	return length;
}

static void fetchSet(const char* romPath, const char* name, long size) {
	static char       block[BLOCK_MAX + 1];
	static raPatch    patch;
	static u32        skip[SKIP_MAX];
	static raHashInfo info;
	char hash[33], query[300], cache[160];
	u32 game = 0;
	int count = 0;
	long status = 0;
	u32 length;
	int chosen = 0;

	printf("\n%.38s\n", name);
	show();
	if (!raHashRom(romPath, hash, &info)) {
		printf("  illisible : %s\n", raHashLastError());
		return;
	}
	snprintf(query, sizeof(query), "r=gameid&m=%s", hash);
	if (!call(query) || !raNetJsonNumber(body, "GameID", &game)) {
		return;
	}
	if (!game) {
		settle(name, size, "-");
		printf("  inconnu de RetroAchievements\n");
		return;
	}
	snprintf(query, sizeof(query), "r=unlocks&u=%s&t=%s&g=%lu&h=0", userEncoded, token, (unsigned long)game);
	if (call(query)) {
		count = raNetJsonIdList(body, "UserUnlocks", skip, SKIP_MAX);
	}

	raPatchReset(&patch, block, BLOCK_MAX);
	patch.skipIds   = skip;
	patch.skipCount = (u16)(count > 0 ? count : 0);
	patch.whenOf    = noDate;
	snprintf(query, sizeof(query), "r=patch&u=%s&t=%s&g=%lu", userEncoded, token, (unsigned long)game);
	if (!get(query, (curl_write_callback)toPatch, &patch)) {
		return;
	}
	raPatchFinish(&patch);
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
	/* A cut or refused reply must not replace a good cache. */
	if (status == 200 && !patch.cutShort && !patch.used && !patch.dropped) {
		settle(name, size, "-");
		printf("  sans succes dispo\n");
		return;
	}
	if (status != 200 || patch.cutShort || !patch.used) {
		printf("  liste non recue, ancienne gardee\n");
		return;
	}
	snprintf(cache, sizeof(cache), CACHE_DIR "/%s.txt", hash);
	length = patch.used;
	pickParse(block, length);
	{
		int i, pass, fits = (length <= RA_TEXT_MAX);

		/* Entière, puis en version courte, et seulement ensuite à toi de choisir. */
		for (pass = 0; pass < 2; pass++) {
			if (pass) {
				pickShorten();
				fits = 1;
			}
			for (i = 0; i < pickCount && fits; i++) {
				if (!picks[i].earned) {
					fits = pickToggle(i);
				}
			}
			if (fits) {
				break;
			}
		}
		if (pass) {
			const int choose = !fits;

			chosen = choose;

			pickShorten();   /* repart de zéro */
			if (!choose) {
				for (i = 0; i < pickCount; i++) {
					if (!picks[i].earned) {
						pickToggle(i);
					}
				}
			}
			length = pickSet(block, hash, name, choose);
		}
	}
	if (writeFile(cache, block, length)) {
		if (length == patch.used) {
			printf("  %u succes prets, %d deja obtenus\n", patch.kept, count > 0 ? count : 0);
		}
		if (patch.dropped) {
			printf("  %u succes sans place\n", patch.dropped);
		} else if (!chosen) {
			settle(name, size, hash);   /* tous passent */
		}
	} else {
		printf("  ecriture impossible\n");
	}
}

static void fetchAll(bool all) {
	int skipped = 0;
	DIR* dir = opendir(ROM_DIR);
	struct dirent* entry;

	if (!dir) {
		printf("Dossier roms/nds introuvable\n");
		return;
	}
	mkdir(CACHE_DIR, 0777);
	if (all) {
		remove(SKIP_FILE);
	}
	while ((entry = readdir(dir))) {
		const size_t length = strlen(entry->d_name);
		char path[600];

		if (length < 5 || entry->d_name[0] == '.' || strcasecmp(entry->d_name + length - 4, ".nds")) {
			continue;
		}
		snprintf(path, sizeof(path), ROM_DIR "/%s", entry->d_name);
		{
			struct stat info;
			const long size = stat(path, &info) ? 0 : (long)info.st_size;

			if (isSettled(entry->d_name, size)) {
				skipped++;
				continue;
			}
			fetchSet(path, entry->d_name, size);
		}
		show();
	}
	closedir(dir);
	if (skipped) {
		printf("\n%d jeu(x) deja regle(s), non reverifie(s)\n", skipped);
	}
}

static void runSync(void) {
	static raConfig config;

	if (!raConfigRead(CFG, &config) || !config.usable) {
		printf("Remplis _nds/nds-bootstrap/ra.cfg\n");
		return;
	}
	curl_global_init(CURL_GLOBAL_DEFAULT);
	curl = curl_easy_init();
	curl_easy_setopt(curl, CURLOPT_USERAGENT, RA_NET_USER_AGENT);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
#ifdef __3DS__
	curl_easy_setopt(curl, CURLOPT_CAINFO, APP_DIR "/cacert.pem");
#endif
	printf("Connexion...\n");
	show();
	if (login(&config)) {
		printf("Compte : %s\n\n", user);
		sendQueue();
#ifdef __3DS__
		hidScanInput();
		fetchAll((hidKeysHeld() & KEY_R) != 0);
#else
		fetchAll(false);
#endif
		printf("\nTermine.\n");
	}
	curl_easy_cleanup(curl);
	curl_global_cleanup();
}

int main(void) {
#ifdef __3DS__
	u32* socket;

	gfxInitDefault();
	consoleInit(GFX_BOTTOM, &bottomConsole);
	consoleInit(GFX_TOP, &topConsole);
	gfxSetDoubleBuffering(GFX_BOTTOM, false);
	/* La console écrit dans une seule image : en alterner deux fait clignoter. */
	gfxSetDoubleBuffering(GFX_TOP, false);
	printf("RA Sync\nR maintenu : tout reverifier\n\n");
	socket = memalign(0x1000, 0x100000);
	if (socket && R_SUCCEEDED(socInit(socket, 0x100000))) {
		runSync();
		socExit();
	} else {
		printf("Reseau indisponible\n");
	}
	printf("\nSTART pour quitter\n");
	while (aptMainLoop()) {
		show();
		hidScanInput();
		if (hidKeysDown() & KEY_START) {
			break;
		}
	}
	gfxExit();
#else
	runSync();
#endif
	return 0;
}
