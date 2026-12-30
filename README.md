# RetroAchievements sur une Old 2DS

Des succès RetroAchievements pour les jeux DS joués en natif sur une Old 2DS, gagnés hors ligne et
envoyés ensuite avec une petite application 3DS, **RA Sync**. Softcore uniquement.

État au 30 décembre 2026. Projet expérimental : garde une copie du nds-bootstrap d'origine.

Les scripts `installer*.sh` et `journaux.sh`, le fichier `ra.cfg` rempli et les binaires compilés sont
dans un dossier de travail à part (`2ds-ra`), **qui n'est pas dans ce dépôt**.

## Sommaire

1. [Fonctionnement](#fonctionnement)
2. [Contenu des dossiers](#contenu-des-dossiers)
3. [Installation](#installation)
4. [Utilisation](#utilisation)
5. [Limites et problèmes connus](#limites-et-problèmes-connus)
6. [Compilation et tests](#compilation-et-tests)
7. [Notes techniques](#notes-techniques)
8. [Historique des problèmes](#historique-des-problèmes)
9. [BreadBox](#breadbox-gbgbcgbanesps1)
10. [Licence et crédits](#licence-et-crédits)

## Fonctionnement

```
RA Sync (3DS)  ── télécharge les listes ──►  _nds/nds-bootstrap/ra/<hash>.txt
                                                      │
Jeu DS (nds-bootstrap modifié)  ◄── lit la liste ─────┘
       │  succès gagné
       ▼
sd:/ra_unlocks.txt  ──►  RA Sync  ──►  retroachievements.org
```

Le code vient du fork [BulbaTrainerYT/Retroachievements-DS-on-3DS](https://github.com/BulbaTrainerYT/Retroachievements-DS-on-3DS),
lui-même basé sur [nds-bootstrap](https://github.com/DS-Homebrew/nds-bootstrap) (GPL-3.0). Les succès
sont évalués par [rcheevos](https://github.com/RetroAchievements/rcheevos) 12.4.0 pendant le jeu.

Pourquoi hors ligne : avec la synchronisation Wi-Fi au lancement du fork (`sync=1`), Chrono Trigger
bouclait sur la cinématique du pendentif. Avec `sync=0`, la radio n'est jamais allumée et la scène
passe.

## Contenu des dossiers

### `2ds-ra` (hors dépôt : outils et fichiers à installer)

| Élément | Rôle |
| --- | --- |
| `installer.sh` | installe le lanceur et `ra.cfg` sur la console |
| `installer-app.sh` | copie RA Sync sur la console |
| `journaux.sh` | récupère les journaux et les listes de succès |
| `installer-breadbox.sh` | installe BreadBox avec succès |
| `ra.cfg` | identifiants et réglages. **Contient le mot de passe : ne jamais le publier** |
| `corrige/nds-bootstrap-release.nds` | lanceur actuel |
| `corrige/nds-bootstrap-stable.nds` | version précédente |
| `app/` | RA Sync (`.cia`, `.3dsx`) et certificats |
| `sauvegarde/` | nds-bootstrap d'origine et sauvegardes de jeux |
| `telechargement/` | version du fork téléchargée, avant modifications |
| `essais/`, `essai-*.patch` | versions de test et pistes abandonnées |
| `journaux/` | journaux récupérés, un dossier par date |
| `BreadBox-RA-*.cia` | versions de BreadBox |

### Ce dépôt (code source, branche `2ds`)

| Chemin | Rôle |
| --- | --- |
| `retail/arm9/source/ra_wifi.c` | lanceur : charge la liste du jeu |
| `retail/cardenginei/arm9_ra/` | évaluation des succès pendant le jeu |
| `retail/cardenginei/arm7/` | écriture de la file sur la carte |
| `retail/cardenginei/arm9_igm/` | menu en jeu, page des succès |
| `retail/common/include/locations.h` | emplacements et tailles mémoire |
| `tools/ra_sync_3ds/` | RA Sync |
| `tools/ra.example.cfg` | modèle commenté de `ra.cfg` |
| `docs/retroachievements.md`, `docs/devlogs/` | documentation du fork d'origine (en anglais) |

## Installation

Il faut une 2DS avec CFW, TWiLight Menu++, FBI et ftpd. Les jeux DS vont dans `sd:/roms/nds/`
(les sous-dossiers ne sont pas parcourus par RA Sync).

1. Remplir `username=` et `password=` dans `ra.cfg`, en partant de
   [`tools/ra.example.cfg`](tools/ra.example.cfg). Garder `sync=0`.
2. Sur la console, lancer **ftpd** et noter son adresse IP.
3. Sur le PC, depuis `2ds-ra` (sans ces scripts, voir ci-dessous) :
   ```sh
   ./installer.sh <IP>
   ./installer-app.sh <IP>
   ```
4. Fermer ftpd, puis installer `sd:/cias/ra-sync.cia` avec **FBI**.

Les trois scripts acceptent aussi le dossier de la carte SD montée à la place de l'IP
(`PORT=` change le port FTP, 5000 par défaut).

Sans les scripts, copier à la main sur la carte SD, après avoir sauvegardé l'original :

| Fichier compilé | Destination |
| --- | --- |
| `retail/bin/nds-bootstrap.nds` | `_nds/nds-bootstrap-release.nds` |
| `ra.cfg` rempli | `_nds/nds-bootstrap/` |
| `tools/ra_sync_3ds/out/ra-sync.cia` | `cias/`, puis FBI |
| un fichier `cacert.pem` (certificats racine) | `3ds/ra-sync/` |

**Revenir au nds-bootstrap d'origine :** `./installer.sh <IP> restaurer`.
La première sauvegarde (`sauvegarde/nds-bootstrap-release.nds`) n'est jamais écrasée.

**Installer une version de test :** `NDS=essais/essaiC.nds ./installer.sh <IP>`.

## Utilisation

### Au quotidien

1. Lancer **RA Sync** (avec Internet) : elle envoie les succès gagnés et prépare les listes.
2. Jouer normalement depuis TWiLight Menu++, sans Wi-Fi.
3. Relancer RA Sync de temps en temps.

Un succès gagné est écrit sur la carte environ une demi-seconde après (30 images). On peut ensuite
quitter avec HOME. La page des succès est accessible dans le menu en jeu de nds-bootstrap.

### RA Sync

- Le journal est sur l'écran du haut, la liste à cocher sur celui du bas. START quitte à la fin.
- Les jeux réglés ne sont plus interrogés : inconnus de RetroAchievements, sans succès, ou dont tous
  les succès passent. La liste est dans `_nds/nds-bootstrap/ra/skip.txt`.
- **Maintenir R au lancement, jusqu'au début de la vérification des jeux, fait tout revérifier.**
  Nécessaire après un ajout de succès sur le site, ou un déblocage sur un autre appareil.

### Quand la liste d'un jeu est trop grande

RA Sync essaie dans cet ordre :

1. la liste complète ;
2. une version courte, sans titres ni descriptions (« en version courte » dans le journal) ;
3. une liste à cocher, si tout ne tient toujours pas.

| Touche | Action |
| --- | --- |
| Haut / Bas | se déplacer |
| Gauche / Droite | changer de page |
| A | cocher ou décocher |
| Y | cocher tout ce qui tient encore, dans l'ordre de la liste |
| X | tout décocher |
| START | valider |

La première fois, les succès sont cochés dans l'ordre du jeu. Le choix est gardé dans
`ra/<hash>.sel`. Quand un succès choisi est obtenu, sa place est remplie automatiquement par les
suivants.

L'en-tête montre les trois limites : nombre (200), texte (29 431 octets) et mémoire (128 Ko). La
colonne de droite donne la mémoire de chaque succès.

### Récupérer les journaux

```sh
./journaux.sh <IP>
```

## Limites et problèmes connus

| Limite | Détail |
| --- | --- |
| Softcore seulement | le serveur ne reconnaît pas ce client en hardcore et classe les succès en softcore |
| 200 succès actifs par jeu | le menu en jeu n'en affiche que 128 |
| Texte et mémoire | les grands jeux ne sont pas suivis en entier (voir ci-dessous) |
| Condition de plus de 32 768 caractères | succès absent de RA Sync, sans message dédié |
| Fenêtre de notification | désactivée tant que `overlay_games=` est vide dans `ra.cfg` |
| Date du succès | c'est celle du **début de la partie**, pas du moment où il est gagné (lire l'horloge en jeu figeait Ketsui) |

Mesures sur PC avec la version courte : Chrono Trigger et Pokémon Ranger : Shadows of Almia tiennent
en entier ; Animal Crossing, 39 succès sur 157 dans l'ordre ; Phoenix Wright, 72 sur 141.

### Animal Crossing : Wild World

Désactiver **la lecture asynchrone de la carte** (« Async card read ») dans les réglages par jeu de
TWiLight Menu++. Sinon le jeu plante au démarrage (écran blanc ou rouge), même avec le
nds-bootstrap officiel testé sans succès.

### Pokémon Ranger : Guardian Signs

Les quatre succès de rang S (70, 140, 210 et 281 Pokémon) font environ 40 500 caractères chacun et ne
peuvent pas être suivis sur la console.

Contournement envisagé, **non essayé** : charger la sauvegarde `.sav` dans un émulateur PC connecté à
RetroAchievements et y faire la capture qui franchit le palier.

### Pas encore vérifié sur console

- la liste sur l'écran du bas et le saut des jeux réglés ;
- la limite de 200 succès, le bouton Y et le remplissage automatique ;
- « Lightest of Accomplishments » (Ranger : Guardian Signs) en jeu.

## Compilation et tests

La compilation exige **libnds 1.8.0** : image `devkitpro/devkitarm:20241104`. Il faut aussi un
binaire `lzss` statique, compilé depuis `lzss.c`, dans un dossier à part (`$OUTILS`).

```sh
# à la racine du dépôt, sous-modules récupérés : git submodule update --init --recursive
gcc -static lzss.c -o "$OUTILS/lzss"

# Lanceur et RA Sync (.3dsx)
podman --cgroup-manager=cgroupfs run --rm --cgroups=disabled --network=none \
  -v "$PWD:/src:Z" -v "$OUTILS:/hostbin:ro,Z" -w /src docker.io/devkitpro/devkitarm:20241104 \
  sh -c 'PATH=$PATH:/hostbin; make RA_LAUNCHER_WIFI=2 && sh tools/ra_sync_3ds/build.sh'

# RA Sync (.cia), après la commande précédente
MAKEROM=<chemin de makerom> BANNERTOOL=<chemin de bannertool> sh tools/ra_sync_3ds/build-cia.sh

# Tests sur PC
bash tools/ra_reader_test.sh
```

Ne pas utiliser `make -j`. Le lanceur sort en `retail/bin/nds-bootstrap.nds`, à
renommer `nds-bootstrap-release.nds`, et RA Sync dans `tools/ra_sync_3ds/out/`.

## Notes techniques

### Fichiers sur la carte SD

| Chemin | Contenu |
| --- | --- |
| `_nds/nds-bootstrap-release.nds` | lanceur utilisé par TWiLight |
| `_nds/nds-bootstrap/ra.cfg` | configuration |
| `_nds/nds-bootstrap/ra/<hash>.txt` | liste du jeu : `id:condition<TAB>titre<TAB>points<TAB>description`, ou `#!id` si obtenu |
| `_nds/nds-bootstrap/ra/<hash>.sel` | succès cochés |
| `_nds/nds-bootstrap/ra/skip.txt` | jeux à ne plus interroger |
| `ra_unlocks.txt` | file d'envoi, 3072 octets ; remplie de zéros quand elle est vide |
| `ra_unlocks.bak` | copie faite avant l'envoi |
| `ra_wifi_launcher.log` | journal du lanceur |
| `3ds/ra-sync/` | RA Sync (`.3dsx`) et `cacert.pem` |

### Mémoire

- La liste chargée en jeu tient dans un bloc de 32 Ko, partagé avec le menu en jeu ; le texte est
  limité par `CARDENGINEI_ARM9_RA_DEFS_TEXT_MAX`, utilisée par le lanceur et par RA Sync.
- rcheevos dispose d'environ 134 Ko et ne vérifie pas ses allocations. Le cardengine contrôle la
  place libre avant d'analyser chaque condition (`CARDENGINEI_ARM9_RA_PARSE_NEED`) et charge les
  plus longues d'abord.
- La version courte retire aussi les zéros en tête des adresses (résultat vérifié équivalent sur
  quatre jeux).

## Historique des problèmes

| Problème | Cause et solution |
| --- | --- |
| Chrono Trigger : Data Abort au lancement | allocation non vérifiée : chargement du plus long au plus court et garde-fou |
| Chrono Trigger : cinématique en boucle | Wi-Fi au lancement : jeu hors ligne (`sync=0`) et RA Sync |
| Pokémon Ranger : transitions manquées | évaluation découpée : mémoire lue une seule fois par image |
| Animal Crossing : écran blanc ou rouge | lecture asynchrone de la carte ; un débordement de liste a aussi été corrigé |
| Suivre tous les succès en RAM étendue | **abandonné** : écran du haut qui clignote en continu (157 succès) |

## BreadBox (GB/GBC/GBA/NES/PS1)

Projet voisin, **en pause** : les succès softcore ajoutés à BreadBox. Code dans
`~/Projets/BreadBox-ra` (branche `retroachievements`). Il utilise le même `ra.cfg` et la même file
d'envoi.

```sh
./installer-breadbox.sh <IP>   # copie BreadBox-RA.3dsx, sans toucher au BreadBox habituel
```

| Système | État |
| --- | --- |
| PS1 | jeux reconnus, envoi confirmé (Xenogears) ; environ 90 % de la vitesse sur la carte du monde |
| GBA | succès déclenché ; envoi en jeu corrigé |
| GB / GBC | connexion et liste confirmées sur GBC |
| NES, mode hors ligne | non essayés |

La version conseillée est `BreadBox-RA-0.9.6.4.cia` (mises à jour désactivées). L'évaluation sur le
second cœur a été abandonnée (`essai-second-coeur.patch`). Le plantage à la sortie d'un jeu terminé
est corrigé dans le code, mais pas dans ce `.cia`.

## Licence et crédits

GPL-3.0, héritée de nds-bootstrap : voir [LICENSE](LICENSE).

- [nds-bootstrap](https://github.com/DS-Homebrew/nds-bootstrap), par le projet DS-Homebrew et ses
  contributeurs ;
- le fork [Retroachievements-DS-on-3DS](https://github.com/BulbaTrainerYT/Retroachievements-DS-on-3DS) ;
- [rcheevos](https://github.com/RetroAchievements/rcheevos), de RetroAchievements ;
- devkitARM et libnds, de [devkitPro](https://devkitpro.org).

Projet non affilié à RetroAchievements, DS-Homebrew ou Nintendo, et non approuvé par eux. À utiliser
avec des jeux que tu possèdes.
