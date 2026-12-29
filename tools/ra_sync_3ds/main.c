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

#ifndef API
#define API "https://retroachievements.org"
#endif
#define APP_DIR    ROOT "/3ds/ra-sync"
#define CFG        ROOT "/_nds/nds-bootstrap/ra.cfg"
#define CACHE_DIR  ROOT "/_nds/nds-bootstrap/ra"
#define QUEUE      ROOT "/ra_unlocks.txt"
#define QUEUE_BAK  ROOT "/ra_unlocks.bak"
#define ROM_DIR    ROOT "/roms/nds"
#define BLOCK_MAX  (CARDENGINEI_ARM9_RA_DEFS_MAX - CARDENGINEI_ARM9_RA_DEFS_HEADER)
#define SKIP_MAX   128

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
	} else {
		char error[120] = "";
		raNetJsonString(body, "Error", error, sizeof(error));
		printf("  %lu : refuse. %s\n", (unsigned long)id, error);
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

static void fetchSet(const char* romPath, const char* name) {
	static char       block[BLOCK_MAX + 1];
	static raPatch    patch;
	static u32        skip[SKIP_MAX];
	static raHashInfo info;
	char hash[33], query[300], cache[160];
	u32 game = 0;
	int count = 0;
	long status = 0;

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
	if (status != 200 || patch.cutShort || !patch.used) {
		printf("  liste non recue, ancienne gardee\n");
		return;
	}
	snprintf(cache, sizeof(cache), CACHE_DIR "/%s.txt", hash);
	if (writeFile(cache, block, patch.used)) {
		printf("  %u succes prets, %d deja obtenus\n", patch.kept, count > 0 ? count : 0);
	} else {
		printf("  ecriture impossible\n");
	}
}

static void fetchAll(void) {
	DIR* dir = opendir(ROM_DIR);
	struct dirent* entry;

	if (!dir) {
		printf("Dossier roms/nds introuvable\n");
		return;
	}
	mkdir(CACHE_DIR, 0777);
	while ((entry = readdir(dir))) {
		const size_t length = strlen(entry->d_name);
		char path[600];

		if (length < 5 || entry->d_name[0] == '.' || strcasecmp(entry->d_name + length - 4, ".nds")) {
			continue;
		}
		snprintf(path, sizeof(path), ROM_DIR "/%s", entry->d_name);
		fetchSet(path, entry->d_name);
		show();
	}
	closedir(dir);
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
		fetchAll();
		printf("\nTermine.\n");
	}
	curl_easy_cleanup(curl);
	curl_global_cleanup();
}

int main(void) {
#ifdef __3DS__
	u32* socket;

	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);
	printf("RA Sync\n\n");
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
