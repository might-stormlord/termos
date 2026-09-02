# Reprise du navigateur — jalons 1 et 2

> **Deux jalons, un seul dossier.** Les §1 à §8 sont le **jalon 1**, « la fenêtre et le
> tuyau » (22 août 2026). Les §9 à §12, après le trait horizontal, sont le **jalon 2**,
> « l'arbre, et une page qui se lit » (1er septembre 2026). Les pièges du §4 valent encore
> tous ; le §10 en ajoute, il n'en remplace aucun.

## Jalon 1 — « la fenêtre et le tuyau »

Ce dossier nait le 22 août 2026, à la fin du jalon 1, **pas quand il sera illisible** (§13 de
la spec). `docs/REPRISE.md` fait déjà près de 1 900 lignes et le chantier navigateur sera,
à terme, aussi gros que le projet actuel — voir son §11 pour le pointeur d'origine. Ce
fichier est pour un lecteur qui n'a **aucune** connaissance préalable : les décisions, la
carte, les pièges qui ont coûté quelque chose, et le bilan mesuré.

**Documents amont, à lire dans cet ordre pour aller plus loin :**
1. `docs/superpowers/specs/2026-08-21-navigateur-design.md` — la spec maîtresse, en entier.
2. `docs/superpowers/plans/2026-08-21-navigateur-j1-fenetre-et-tuyau.md` — le plan du jalon 1.
3. `.superpowers/sdd/2026-08-21-navigateur-j1-fenetre-et-tuyau/task-12-report.md` — le rapport
   de mesure de la tâche 12 (celle qui a écrit ce dossier), avec chaque commande et chaque
   verdict.

**État au 22 août 2026 : le jalon 1 est livré.** Le Navigateur existe dans le menu, tourne
dans son propre processus, affiche un fichier texte local replié à la largeur de sa fenêtre,
défile, se redimensionne, et sa mort (crash ou blocage) ne coûte ni le bureau, ni un zombie,
ni une boucle active. Quatorze tâches (0 à 12, plus 9 bis -- voir `ls .superpowers/sdd/2026-08-21-navigateur-j1-fenetre-et-tuyau/task-*-brief.md`), **1 579** cas de test, 0 échec en Release et sous ASan/UBSan.

---

## 1. Les quatre décisions verrouillées (§3 de la spec)

Prises par l'utilisateur avant la première ligne de code ; elles ne se rouvrent pas sans
raison neuve.

- **3.1 — Images en demi-blocs, couleur vraie.** `U+2580 ▀`, avant-plan/arrière-plan RGB
  indépendants par cellule. Seule technique qui garde l'apparence d'origine ; le cœur de
  rendu existant (`Cell`, `char_width`) n'en a besoin d'aucune ligne neuve.
- **3.2 — Zéro ligne de code empruntée.** TLS, X.509, la crypto, `inflate`, PNG/JPEG/WebP, le
  moteur JS : tout est écrit à la main. Risque assumé (une pile crypto maison peut se
  compromettre à distance) ; les vecteurs de test, eux, sont de la donnée, pas de
  l'implémentation.
- **3.3 — Le moteur tourne dans son propre processus.** `termos --web-renderer`, un
  `socketpair`, l'`App` (`WebApp`) reste mince. Un défaut de parseur sur une page hostile coûte
  un onglet, jamais la session ; et c'est ce qui rend le DNS possible (`getaddrinfo` bloque, le
  démon ne peut pas se le permettre).
- **3.4 — JavaScript dès la première ligne du DOM.** Le DOM naît scriptable pour ne pas avoir
  à le réécrire plus tard ; conséquence assumée : le premier jalon ne peut pas être « une page
  à l'écran », d'où l'ordre inversé du §14.1 (protocole et fenêtre d'abord, HTML/CSS/JS après).

## 2. Les deux décisions du §17, et ce qui les a tranchées

Ouvertes pendant la conception, fermées le 21 août 2026 — **avec la raison qui a tranché**,
pas seulement le choix.

- **17.1 — `font-size` pilote une hauteur RELATIVE** (multiples de la ligne de la racine),
  jamais des pixels absolus. **Ce qui a tranché** : la formule absolue, mesurée, donnait
  **2 rangées** pour un paragraphe web ordinaire (16 px × 1,5 = 24 px = 1,5 cellule, arrondi
  au-dessus) et mettait un `<h1>` à la **même hauteur** que le corps — ce n'était pas un
  arbitrage, c'était un défaut qui divisait le viewport utile par deux tout en effaçant la
  distinction qu'il devait servir.
- **17.2 — Le bureau possède la sélection ; le démon fabrique lui-même l'OSC 52.** **Ce qui a
  tranché** n'est pas un argument de conception : *chez cet utilisateur, copier depuis le
  terminal ne fonctionne pas* (coller, oui — cause non diagnostiquée). Le repli « `Maj`+glisser
  suffit » sur lequel reposait le « non » de `REPRISE.md` §3 n'existe donc pas ici : « non »
  voulait dire « un navigateur dont on ne peut rien copier ». Le transport reste un invariant
  strict : le démon **valide** la chaîne et fait lui-même l'encodage base64 — aucun octet venu
  d'une application n'est relayé tel quel. Conséquence à honorer **dès le J4** : la
  correspondance cellule → nœud doit exister dès la première ligne de peinture, elle ne se
  reconstitue pas après coup.

## 3. La carte des modules

```
src/web/wire/        wire.hpp, wire.cpp        Le second protocole (App <-> moteur), PAS
                                                sshos::Msg. ToEngine (Open/Close/Navigate/
                                                Viewport/KeyIn/MouseIn/Credit/Stop), FromEngine
                                                (Grid/Status). Grille complète, jamais un diff.
src/web/url/          url.hpp, url.cpp          Le parseur d'URL WHATWG (~1 322 lignes, 891
                                                vecteurs officiels dans tests/vectors/).
src/web/loader/       loader.hpp, loader.cpp    Loader asynchrone DANS SA FORME (start/poll/
                                                cancel), synchrone dans son corps au J1.
                                                Schémas file: et data: ; tout autre schéma rend
                                                une erreur nommée (l'aiguillage précède
                                                l'implémentation, §14.1).
src/web/engine/       interrupt.hpp/.cpp        La couture d'interruption : passée par
                                                référence dans toute boucle longue, consultée
                                                une fois sur 256 (kPollInterval) pour rester
                                                gratuite dans le corps chaud.
                      page.hpp/.cpp             Page (abstraite) + PlainTextPage : le repli qui
                                                garde la correspondance rangée -> décalage
                                                source (text_in_range/source_at, orphelines
                                                déclarées jusqu'au J4).
src/web/renderer/     renderer.hpp/.cpp         RendererCore (PUR : ni descripteur, ni
                                                horloge) + run_renderer (la boucle, qui ne
                                                décide de rien). Défilement PgUp/PgDn/molette,
                                                crédit d'une trame, journal du moteur.
src/apps/browser/     browser.hpp/.cpp          WebApp, l'App mince : chrome (barre d'URL,
                                                ligne d'état, bandes), EngineRestartBudget,
                                                détection « moteur semble bloqué ».
                      urlbar.hpp/.cpp           UrlBar, souris d'abord : back/forward/reload-
                                                stop/texte, édition en place, sélection totale
                                                au premier caractère.
                      band.hpp/.cpp             ErrorBand ([Recharger]) et la bande d'attente
                                                ([Attendre] [Arrêter], tâche 11).
                      spawn.hpp/.cpp            spawn_engine() : fork/exec, bac à sable
                                                (RLIMIT_AS/NPROC/FSIZE/CORE, no_new_privs,
                                                setsid, sacrifice_to_oom, tuyau de rapport
                                                d'échec d'exec).
src/app/catalog.cpp   (modifié, 14 insertions)  {"navigateur", "Navigateur", &make_browser},
                                                plus make_browser() et deux #include
                                                (apps/browser/browser.hpp et spawn.hpp).
                                                ⚠️ « 1 ligne » était le PLAN (§14.4), pas
                                                le livré — corrigé à la revue finale, I3 de
                                                la tranche 5. Elle en comptait alors 12,
                                                dont daemon/daemonize.hpp : c'était la
                                                SEULE entorse de couches délibérée du
                                                jalon, et elle était invisible ici. Cet
                                                include a disparu depuis (le moteur se
                                                lance par l'INODE, engine_exe_path()), donc
                                                l'entorse n'existe plus — mais la carte des
                                                modules doit dire le livré, pas la
                                                prescription. Re-dérivable :
                                                `git diff --numstat bc17760 -- src/app/catalog.cpp`.
src/main.cpp          (modifié)                 La branche --web-renderer, avant
                                                current_socket_name(), absente de `usage:`.
src/common/           drain.hpp                 LA BOUCLE DE LECTURE, une seule fois pour les
                                                DEUX frontières (démon<->client et
                                                navigateur<->moteur). Ajoutée au tour de
                                                correction final : les deux copies écrites à
                                                la main avaient le MÊME trou -- aucune ne
                                                testait `failed()` entre deux `read()` --, et
                                                ce trou est un GEL DÉFINITIF du bureau.
                                                Patron sur le décodeur : les deux frontières
                                                n'en partagent pas le type, seulement le
                                                contrat (`feed`, `failed`).
                      framing.hpp/.cpp          LE CADRAGE, extrait de proto.cpp à la TÂCHE 0
                      wirebuf.hpp               (`820346b`) : `FrameReader`/`ByteReader`, le
                                                plafond de trame, et l'échec COLLANT
                                                (`failed()`) sur lequel repose drain.hpp.
                                                `Decoder` (proto.cpp) devient une enveloppe
                                                mince par-dessus. Re-dérivable :
                                                `git diff --numstat bc17760 HEAD -- src/common/`
                      overloaded.hpp            L'idiome overloaded, réutilisé (pas recopié)
                                                pour le std::visit exhaustif du moteur.
                      errmsg.hpp, oom.hpp/.cpp   strerror_fr() partagé avec Pty::spawn ;
                                                sacrifice_to_oom() (oom_score_adj = +500).
```

Dix fichiers `.cpp` neufs sous `src/web/` et `src/apps/browser/` (`git ls-tree -r --name-only HEAD -- src/web src/apps/browser | grep -c '\.cpp$'` -- corrigé au tour de correction 1, M2 : disait « onze »), zéro constructeur global
(`nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep web` est vide), zéro
modification de `CMakeLists.txt`.

⚠️ **Sept autres fichiers suivis ont été MODIFIÉS hors de `src/web/` et
`src/apps/browser/`**, qu'aucune ligne de cette carte n'étiquette : `common/proto.hpp`
et `common/proto.cpp` (allégés par la tâche 0 : 52 insertions contre 171 suppressions),
`input/events.hpp`, `daemon/daemon.cpp`, `daemon/session.cpp`, `pty/pty.cpp`,
`client/restart.hpp`. La liste
exacte se re-dérive — les créations y portent 0 suppression, les modifications non :
`git diff --numstat bc17760 HEAD | grep -E '\.(cpp|hpp)$'`.

## 4. Les pièges de ce jalon — ce qu'ils ont coûté

1. **Le glob de `tests/` n'est PAS récursif.** `file(GLOB … tests/test_*.cpp)` ignorerait en
   silence un `tests/web/test_x.cpp` : tous les fichiers de ce jalon sont à plat
   (`tests/test_web_*.cpp`, `tests/test_browser*.cpp`). Rappelé à chaque tâche : coût réel nul
   ici, mais c'est la discipline qui l'a tenu à zéro.
2. **Aucun constructeur global non trivial dans `src/web/`.** `src/**/*.cpp` est lié dans le
   démon par un glob récursif ; un constructeur global s'y exécuterait au démarrage du bureau.
   Tables en `inline constexpr` ou statiques locales de fonction partout où le motif tentait.
3. **`src/main.cpp` est hors de `sshos_core`.** Rien de ce qui s'y trouve n'est testable ; la
   branche `--web-renderer` en une ligne (§14.4) a été gardée délibérément minimale pour ne
   rien y cacher.
4. **`[[nodiscard]]` a aveuglé `balayage.py`** (règle neuve de ce jalon, **§15.1 de la
   spec** ; reprise dans les contraintes globales du plan, `global-constraints.md:47` — il
   n'y existe aucune section numérotée « 4 ») : le motif `DECL` de l'outil exige qu'une
   déclaration commence par une lettre,
   et `[[nodiscard]] bool ok() const` lui devenait invisible. **Troisième fois que cet outil
   est pris en défaut** (les deux premières sont au §9 bis de `REPRISE.md`) ; corrigé à la
   tâche 6, éprouvé contre une réponse connue.
5. **`balayage.py` indexe par nom NU, pas qualifié par classe** — voir §7 ci-dessous, ouvert.
6. **`sonde.screen()` ignore les séquences d'effacement** (`\033[K`, `\033[2J`) : ce n'est pas
   un émulateur VT complet, juste un rejeu cellule par cellule des positions et écritures.
   Rencontré pour de vrai en tâche 12 : juste après un redimensionnement de fenêtre, une simple
   `suivre()` peut laisser des fragments de l'ANCIEN rendu (plus large) dans la grille
   **rejouée** — pas à l'écran réel, seulement dans le témoin de la sonde. Parade : forcer un
   repeint complet (`grid_has()`, qui envoie `\x01r`) avant de lire, jamais juste après un
   geste qui change la géométrie.
7. **Deux fenêtres portent la même décoration `[×]`.** Le bureau ouvre un Terminal par défaut
   au démarrage ; une sonde qui cherche la PREMIÈRE occurrence de `[×]` dans la grille ferme
   le Terminal (qui demande confirmation, un shell y tourne) au lieu du Navigateur (qui n'en
   demande aucune, `App::can_close()` par défaut). Rencontré pour de vrai en écrivant la
   vérification du critère 5 (tâche 12) : chercher le bouton sur la ligne de titre qui porte
   le nom de LA fenêtre visée, jamais la première correspondance brute.
8. **Consolider trois sondes en une seule peut FABRIQUER un faux échec.** Le critère 3 laisse
   la fenêtre élargie derrière lui ; le critère 4 y mesure alors un défilement qui n'a plus
   lieu d'être, et rapporte un échec qui n'appartient pas au code. Un bureau neuf par
   critère — voir §5. Trouvé en versionnant `verif_criteres_j1.py`, pas avant.

⚠️ **Les quatre pièges suivants n'ont pas été trouvés en écrivant ce jalon : ils ont été
trouvés en le RELISANT** (revue, tour de correction 1). Le détail complet et la commande de
chaque vérification vivent dans la section « Tour de correction 1 » du rapport de la tâche 12
— ce qui suit n'en est que le résumé qui coûte le moins à relire.

9. **Un prédicat tranché sur `lignes[:1]` ne peut jamais échouer.** `verif_criteres_j1.py`
   vérifiait la molette du critère 4 sur la SEULE rangée 0 (la barre de titre du Terminal),
   où le texte cherché ne peut structurellement jamais apparaître — le critère était vert
   même molette débranchée. Coût : la moitié « molette » du critère 4 n'a jamais rien prouvé
   depuis `f02e56b`.
10. **Un bureau fraîchement démarré N'A PAS un fond entièrement vide.**
    `Session::ensure_window()` (`session.hpp:222`, `session.cpp:838`, gardée par `seeded_`)
    y ouvre un Terminal (`kDefaultApp`, `session.cpp:47`) au rectangle par défaut
    (`kDefaultRect`, `wm/manager.cpp:10`) ; cliquer dans son rectangle livre le clic
    à LUI, pas au bureau, et `Session::on_mouse()` n'ouvre le menu contextuel que si
    `wm_.hit() == nullptr`. `verif_navigateur.py` cliquait dedans : aucun menu ne s'ouvrait
    jamais, et la vérification retombait par coïncidence sur l'entrée du panneau. Coût :
    le critère 1 était démontré par un geste différent de celui annoncé depuis sa toute
    première version.
11. **Diviser une rafale de terminal entier par un compte de cellules de CONTENU SEUL n'est
    pas une mesure, c'est un mélange.** `mesure_bande_passante.py` rapportait 2,125 o/cellule
    (1,30× la référence du §11) en divisant les 7 649 octets de TOUT le terminal (cadre,
    barre d'URL, panneau, compteurs) par les 3 600 cellules du seul contenu. Imputer chaque
    octet à sa rangée (dernier `CUP` fixé) donne le vrai chiffre : **1,636 o/cellule, 1,00×**
    — le jalon est meilleur que ce que son propre bilan annonçait.
12. **Un `return` anticipé DEPUIS L'INTÉRIEUR d'un `try` saute tout ce qui vit textuellement
    APRÈS le `try/finally`, même si le `finally` lui-même s'exécute.** Les trois sondes de
    cette tâche revérifiaient le pid du bureau réel APRÈS leur bloc try/finally -- donc sur
    AUCUN chemin d'abandon anticipé, précisément le cas où cette vérification aurait servi.
    Corrigé en déplaçant le corps de chaque sonde dans une fonction imbriquée : un `return`
    depuis là ne quitte plus que cette fonction, jamais `main()`.

## 5. Les sondes de bout en bout

Sept outils versionnés, tous à REJOUER plutôt qu'à croire. Aucun ne touche le bureau réel :
`sonde.spawn()` isole son démon d'essai par `TERMOS_BOOT_ID`.

⚠️ **Avant ET après chaque sonde, relever le pid du bureau réel par le LANCEUR installé**
(`~/.local/bin/termos --status`), jamais par le binaire nu (`~/.local/libexec/termos --status`
répond « aucun démon » alors que le bureau tourne). Quatre sondes de ce projet ont déjà tué la
session de travail de l'utilisateur.

| Outil | Ce qu'il prouve |
|---|---|
| `tools/verif_navigateur.py` | Critères 1 et 2 : le Navigateur s'ouvre **au clic** dans le menu, et `file:///etc/os-release` s'affiche vraiment, replié à la largeur de la fenêtre. |
| `tools/verif_criteres_j1.py` | Critères 3, 4 et 5 : redimensionner replie autrement, `PgDn`/molette défilent dans le moteur, fermer la fenêtre fait disparaître `--web-renderer` sans zombie. |
| `tools/verif_moteur_meurt.py` | Le premier des trois chemins de mort (tâche 5, `799bedb`) : un moteur tué à la main (`kill -9`, la simulation d'un OOM-kill) ne coûte ni le bureau, ni un zombie, ni un écran blanc, ni une boucle active. Verdict : `MORT DU MOTEUR VERIFIEE`. |
| `tools/verif_moteur_bloque.py` | Le deuxième (tâche 11, `66d98ba`) : un moteur VIVANT mais `SIGSTOP`é fait apparaître la bande `[Attendre] [Arrêter]`, la cadence du bureau NE BOUGE PAS pendant l'attente (jiffies mesurés), et `[Arrêter]` est le SEUL chemin qui tue. ⚠️ `SIGSTOP` est asynchrone : la sonde polle la colonne `STAT` de `ps` jusqu'à `T` avant d'envoyer le moindre geste. Verdict : `MOTEUR BLOQUE VERIFIE`. |
| `tools/verif_pair_felon.py` (+ `tools/pair_felon.cpp`) | Le troisième (tour final, `ec54b1c`) — **la sonde que le ruling F-R2 exigeait pour le C1/I1** : un pair qui écrit sans fin ne gèle pas le bureau. Elle pilote un client félon, pas un moteur félon (depuis `engine_exe_path()` on ne peut plus substituer le binaire du moteur ; la socket, elle, est ABSTRAITE, donc tout processus du même uid l'ouvre). Ce qui discrimine est le PLUS LONG SILENCE, pas le total. Verdict : `PAIR FELON SURVECU`. |
| `tools/verif_contrepression.py` | ⚠️ **CORRIGÉ AU TOUR DE CORRECTION 1 (revue, I5)** : un client qui ne lit jamais ne fait pas tomber le démon (`Dirty` observable et absent). Ce qu'elle ne prouve **pas** : que la file `client->out` reste bornée — sa PROFONDEUR n'est mesurée nulle part, et ce scénario précis (le client cesse de lire, donc `push()` cesse d'être appelé) ne peut de toute façon jamais approcher le plafond de 1 Mio. Voir la section « Tour de correction 1 » du rapport, constat I5, pour la dérivation complète. |
| `tools/mesure_bande_passante.py` | Les octets par cellule d'un repeint complet, du plus PETIT défilement réellement disponible (un cran de molette, 3 rangées — il n'existe aucune commande d'une seule ligne au J1), d'une frappe dans la barre d'URL. |

⚠️ **Un bureau NEUF par critère dans `verif_criteres_j1.py`** — la raison est au piège 8 du §4,
et elle a fabriqué un faux échec avant d'être comprise.

## 6. Bilan du jalon — mesuré, pas cité

⚠️ Aucun compte de tests n'est écrit nulle part dans le code, les scripts ou la CI : le
critère est « zéro échec ». Ce dossier a déjà menti trois fois sur des totaux — les commandes
ci-dessous sont celles à rejouer, jamais un chiffre à recopier.

| Mesure | Valeur (22 août 2026) | Commande |
|---|---|---|
| ⚠️ Tâches livrées — **CORRIGÉ AU TOUR DE CORRECTION 1 (M1) : 12 était faux** | **14** (0 à 12, plus 9 bis) | `ls .superpowers/sdd/2026-08-21-navigateur-j1-fenetre-et-tuyau/task-*-brief.md \| wc -l` |
| Cas de test, total dépôt | **1 579** (1 561 à `751c082`, avant le tour de correction final) | `grep -ch '^TEST(' tests/*.cpp \| awk '{s+=$1} END {print s}'` |
| Cas ajoutés par ce jalon | **245** (116 `web_` + **123** `browser_` + 6 `drain_`), contre le même compte à `eb4674d` (1 334) — et 1 334 + 245 = 1 579, sans reste : aucun cas d'avant le jalon n'a été retiré | idem |
| Suite, Release | **1 579 cas, 0 échec**, ~38 s | `./build-release/termos_tests` |
| Suite, Debug (ASan+UBSan) | **1 579 cas, 0 échec**, ~92 s, 0 rapport sanitizer | `./build-debug/termos_tests` |
| ⚠️ Avertissements de compilation — **NON RE-DÉRIVABLE JUSQU'AU TOUR DE CORRECTION FINAL (M3 de la tranche 5)** : sur un arbre à jour, `cmake --build` ne recompile rien et n'émet donc zéro avertissement de façon VACUE. La commande ci-contre reconstruit TOUT dans un répertoire neuf, hors de l'arbre. | **0** (`-Wall -Wextra -Wpedantic -Werror`), sur une reconstruction complète | `cmake -S . -B /var/tmp/rebuild -DCMAKE_BUILD_TYPE=Release && cmake --build /var/tmp/rebuild -j"$(nproc)" 2>&1 \| grep -cE 'warning:\|error:'` |
| `couches.py --strict` | **0 arête interdite** (1 exemption nommée : `web/renderer -> daemon` pour `Journal`) | `python3 tools/couches.py --strict` |
| ⚠️ `couches.py --essai` — **CRITÈRE INVERSÉ À LA REVUE FINALE (I1 de la tranche 5)** : `essai()` rendait **1 dans les deux branches**, épreuve réussie ET épreuve cassée (démontré en cassant `refus()`). « NON NUL », le critère documenté ici, lisait donc une auto-épreuve cassée comme une auto-épreuve réussie — le seul contrôle qui certifie le vérificateur, et sa moitié lisible par une machine ne discriminait rien. | **0, arête nommée** (auto-épreuve réussie) ; non nul = le script est cassé | `python3 tools/couches.py --essai` |
| ⚠️ `balayage.py`, référence avant J1 (`eb4674d`) — **LA COMMANDE IMPRIMÉE ICI NE RENDAIT PAS CE CHIFFRE (revue finale, C1 de la tranche 5)** : `/var/tmp/essai_bal` est un répertoire jetable qui ne survit pas, et sur une racine vide l'outil affichait « 0 candidats, dont 0 a trancher » en rendant **rc=0**. L'étape qui peuple la racine ne vivait que dans la docstring de l'outil. Depuis, une racine sans fichier source **sort 2 et le dit** — et les deux lignes sont imprimées ensemble. | 18 candidats, 14 à trancher | `rm -rf /var/tmp/essai_bal && mkdir -p /var/tmp/essai_bal`<br>`git archive eb4674d src tests \| tar x -C /var/tmp/essai_bal`<br>`python3 tools/balayage.py --racine /var/tmp/essai_bal \| tail -1` |
| `balayage.py`, après J1 | 19 candidats, 16 à trancher — **+2, tous deux `Page::text_in_range`/`source_at`, déclarés orphelins à la tâche 7** | `python3 tools/balayage.py` |
| ⚠️ Bande passante, repeint complet 100×36 — **CORRIGÉ AU TOUR DE CORRECTION 1 (revue, I1) : la ligne d'avant divisait une trame de TERMINAL ENTIER par un compte de cellules de CONTENU SEUL** (7 649 o / 3 600 cel = 2,125 -- deux grandeurs différentes, jamais comparables) | **5 890 o (contenu seul, imputé par rangée) / 3 600 cellules = 1,636 o/cellule** ; 7 649 o / 4 080 cellules = 1,875 o/cellule sur le terminal entier | `tools/mesure_bande_passante.py` |
| … facteur contre la référence §11 (1,63 o/cellule, simulée, CONTENU SEUL) | **1,00×** (corrigé ; disait 1,30×) — le jalon est meilleur que ce que l'ancien bilan annonçait | idem |
| Défilement d'un cran de molette (3 rangées, pas 1 — §14.5 clarifié) | 5 146 o (contenu seul) / 5 162 o (terminal entier) | idem |
| Une frappe dans la barre d'URL | 34 o (terminal entier ; 0 o imputé au contenu, la barre d'URL n'EST PAS le contenu) | idem |
| Mutations, campagnes de tâche (déjà closes, recomptées ici, pas citées) | ⚠️ **CORRIGÉ AU TOUR DE CORRECTION 1 (revue, I3) : la commande imprimée avant ne rendait pas le chiffre annoncé** (`grep` sans `-i`, insensible NI à la casse NI à l'accent, ratait « ÉQUIVALENCE » et « MUTATION ÉQUIVALENTE, DÉCLARÉE » presque partout — 3 résultats au lieu de 19). Recompté avec la commande qui suit : **19 occurrences brutes**, dont 3 de prose (pas des déclarations : `url.cpp:24,832,1071`), 1 trou de test explicitement ASSUMÉ, PAS une équivalence (`loader.cpp:198`, `M8_read_error_ignored`), et 1 équivalence **RETIRÉE** au tour de correction final (`band.cpp:41` : « CE `- 2` EST UN CONTRAT, PLUS UNE ÉQUIVALENCE DÉCLARÉE » — la mutation `M2_band_gap_becomes_zero` meurt désormais) → **14 équivalences déclarées** dans `src/web`+`src/apps/browser` (`urlbar.cpp:65,148` · `page.cpp:29` · `renderer.cpp:128` · `band.cpp:58,85` · `browser.cpp:150,305,414,761` · `url.cpp:572,626,1067,1110`, ce qui recoupe les « 14 mutations déclarées équivalentes » du §6 de `task-12-report.md`) ; **15 mentions de survivantes devenues des cas** dans **6** fichiers de test | `grep -rniE "quivalen" src/web src/apps/browser` |
| Campagne confirmatoire de la tâche 12, `interrupt.cpp` | **7 mutations, 7 mortes, 0 survivante** | `tools/mutation.py` (copie jetable, §6 du rapport -- corrigé au tour de correction 1, M3 : disait §7) |
| Campagne confirmatoire de la tâche 12, `spawn.cpp` | **5 mutations : 4 mortes au premier tour, 1 survivante réelle** (`devnull` non refermé au-delà de 2, fd fantôme hérité par le moteur) **→ un cas neuf** (`browser_spawn_never_leaks_the_dev_null_descriptor_above_stderr`), **rejouée : 5/5 mortes** | idem |
| ⚠️ Mutations invalides (-Werror), gabarit du brief §7 — **ABSENTE JUSQU'AU TOUR DE CORRECTION 1 (M5), non déclarée comme non mesurée** | **0 sur les deux campagnes de la tâche 12** (interrupt.cpp et spawn.cpp, mesuré : aucune des 12 mutations essayées n'a cassé la compilation). Le compte AGRÉGÉ sur les 14 tâches n'est PAS centralisé quelque part de rejouable — chaque campagne de tâche a vécu et péri dans sa propre copie de `/var/tmp`, conformément à la règle « jamais /tmp, jamais gardée d'une tâche à l'autre ». Dire « 0 » pour tout le jalon serait citer, pas mesurer : non mesurable rétroactivement, dit ici plutôt que passé sous silence. | logs des deux campagnes de la tâche 12, cités ci-dessus |

## 7. Ce qui reste ouvert à la fin du J1

⚠️ **Toute citation « fichier:ligne » de ce dossier est datée du commit qui l'a écrite.**
Quatre d'entre elles avaient dérivé en moins de six heures. **Vérifier au `grep`, jamais
au `sed -n Np`,** avant de croire une ligne citée ici — c'est vrai de ce §7 comme du reste
du fichier.

| Point | Pourquoi il n'est pas fait |
|---|---|
| **L'ASCII fallback est testé mais INATTEIGNABLE.** `Host`/`App` n'exposent aucun signal « client UTF-8 » ; `Session::border()` ne sort jamais de la session ; `apps/files/files.cpp:264` code EXACTEMENT le même `Border::Unicode` en dur. | Câbler ça étend le contrat `App` partagé par `Terminal`, `Files` ET `Editor` — une décision de jalon, pas un correctif de barre d'URL. |
| ⚠️ **`balayage.py` indexe par nom NU — CORRIGÉ AU TOUR DE CORRECTION 1, l'énoncé d'avant inversait le sens du fait.** Une méthode dont le nom collisionne avec un appel ailleurs est invisible à l'outil : `Page::layout`, `Loader::start`/`poll`/`cancel` ont chacune un appelant de PRODUCTION, vérifié à la tâche 9 bis et écrit noir sur blanc dans leur propre en-tête (`page.hpp:33`, `loader.hpp:88` : « APPELANT DE PRODUCTION (tâche 9 bis) ») — mais `balayage.py` ne le confirmera JAMAIS, parce qu'un homonyme (`Panel`/`Menu`/`Help`/`Modal`/`Band::layout`, `FileJob::cancel`) rend le nom nu `src>0` ailleurs dans le dépôt. Ce ne sont PAS des méthodes mortes : c'est l'angle mort de l'outil qui est réel, pas l'inverse. `loader.hpp:99-100` le dit lui-même (corrigé au tour de correction 2, ND-3 : citait `page.hpp:39-41` par erreur) : « ne pas lire son absence de la liste des candidats comme une preuve qu'elle a un appelant ». Deux autres angles morts ont été réparés en chemin (attributs en tête de ligne ; `using`). ⚠️ Un troisième, longtemps annoncé (« un attribut SEUL sur la ligne au-dessus d'une déclaration »), **a été éprouvé et n'existe pas** : `decl()` est sans état, la ligne de déclaration commence alors par une lettre et `DECL` la capture normalement — vérifié sur les trois formes (déclaration nue, définition en ligne, signature étalée sur deux lignes), toutes précédées d'un `[[nodiscard]]` seul, avec `python3 tools/balayage.py --racine <racine d'essai>` : les trois ressortent. Le seul angle mort réel qui subsiste est l'indexation par nom NU. | L'indexation qualifiée par classe est le correctif propre ; différé (outil transverse, pas spécifique à ce jalon). |
| **`Page::text_in_range()` / `source_at()` sans appelant de production.** Aucune sélection n'existe au J1. Gardées parce qu'elles forcent la mise en page à conserver les décalages source, ce qui ne se reconstitue pas après coup ; leurs tests prouvent la correspondance, pas son usage. Premier appelant : J4. **Ne pas les retirer en croyant nettoyer.** | Sélection = §17.2, tranchée « oui », exigée dès J4. |
| ⚠️ **`col_source` (`display_list.hpp:24`) mélange deux systèmes de coordonnées dès qu'un nœud Text porte une référence de caractère** — déclaré et mesuré sur place (`display_list.hpp:28-50`) : sur `<p>a&amp;b&amp;c&amp;d&amp;e</p>`, la colonne 2 vise l'octet source 32 au lieu de 36, la colonne 8 vise 38 au lieu de 53. La dérive ne peut que RAPETISSER un décalage, jamais sortir du nœud : **conséquence nulle au J2**. | La correction exacte demande un décalage source PAR POINT DE CODE, porté du tokeniseur (`CharacterToken::offset`) jusqu'au nœud Text — or `Mutation::append_data()` fond des milliers de jetons en UN nœud et ne garde qu'une ÉTENDUE. Un champ de plus par nœud Text, sur le chemin le plus chaud du jalon : différé. **Exigible avant la sélection du J4**, qui a besoin d'une correspondance exacte. |
| **`Journal` vit sous `daemon/`.** `web/renderer/renderer.cpp` en ouvre un pour raconter sa propre mort (un journal tenu par le survivant ne peut pas la raconter). `couches.py` porte l'arête comme exemption NOMMÉE, pas silencieuse. | Le déplacer vers `common/` touche les fichiers du démon ; ce jalon a assez de pièces mobiles. |
| **`EngineRestartBudget` duplique l'algorithme de `RestartBudget`** (`src/client/restart.hpp`) à l'identique — **PRESCRITE par la spec** (l.355, « un `RestartBudget` de la même forme que `src/client/restart.hpp` ») et justifiée sur place en dix lignes à la naissance de la classe (`src/apps/browser/browser.hpp:170-179`, `799bedb` — dix-neuf commits avant `cc934fe`, qui a écrit ce dossier) : l'inclure depuis `apps/browser` créerait une arête `apps/browser -> client` qu'aucune règle de `couches.py` n'attend. Ils partagent une DISCIPLINE, pas un type. | Layering strict ; fusionner demanderait un point d'extension partagé qu'aucune tâche n'a demandé. |
| ~~**`kWireVersion` est défini et jamais vérifié.**~~ **CLOS À LA REVUE FINALE (I1 de la tranche 3).** Le scénario redouté était réel et pire qu'annoncé : `make_browser()` lançait le moteur par le **chemin installé**, pas par l'inode, donc un démon survivant à une mise à jour lançait une AUTRE version comme moteur, sur un protocole **sans poignée de main de version**. Le correctif est `engine_exe_path()` (`/proc/self/exe`, voir `apps/browser/spawn.hpp`) : les deux processus sont désormais toujours la même image, la question de version ne se pose plus, et `kWireVersion` a été **retirée** plutôt que câblée. Effet de bord : `catalog.cpp` n'inclut plus `daemon/`. | — |
| **Trois littéraux de chaîne corrompus par un renommage de contrôleur** : `tests/test_browser.cpp:531` et `tests/test_web_renderer.cpp:325,337`. Le mot français « deux » (à côté de « un ») est devenu `"two_labels"` des deux côtés, mais il n'y jouait pas le même rôle : dans `test_web_renderer.cpp` c'est une URL arbitraire (toute URL invalide fait l'affaire, et le commentaire l.308 « « un » ET « two_labels » NE SONT PAS DES URL VALIDES » devient absurde à la lecture) ; dans `test_browser.cpp` ce n'est **pas une URL du tout**, mais le TEXTE d'une rangée de grille passé à `grid_saying()` (déclarée l.94), un contenu de page quelconque — le test qui l'entoure, `browser_credits_the_newest_frame_when_several_arrived_before_a_paint`, ne parle jamais d'URL. Les tests restent corrects des deux côtés. | Cosmétique, sans effet sur le comportement testé ; corrigé le jour où ce fichier est retouché pour autre chose. |
| **`cols == 0` diverge dans `PlainTextPage::layout()`.** `cols_` est écrit avec l'argument BRUT, mais `wrap_line()` reçoit une valeur bornée (`safe_cols = cols == 0 ? 1 : cols`) — les deux divergent exactement à zéro. Marqué dans le code même : « jamais mesuré par un test ». | Une largeur de viewport nulle n'est pas un cas que le reste du moteur exclut lui-même ; garde-fou posé par prudence, jamais exercé. |
| **Différé au-delà de ce jalon, avec sa raison** : le bac à sable **seccomp-BPF** (§7 — pas encore de crypto maison à protéger ; conséquence : si `openat` est interdit après armement, pas de cache disque en v1) et **`tools/atteignabilite.py`** (§15.2 — attend un second satellite de `src/web/`, `balayage.py`+`couches.py` suffisent tant qu'il n'y en a qu'un ; ⚠️ le lier au vrai `termos`, JAMAIS à `termos_tests`, qui garde tout vivant). | Écrit une fois pour ne pas être redécouvert comme un oubli. |
| Les onglets multiples (« `kMaxRenderers = 8` » cité en commentaire, `renderer.hpp:171`, dans le bloc 170-180) : le protocole porte `TabId` depuis la tâche 1, l'`App` n'en gère qu'un (`kTab = 0` codé en dur). Piège déjà noté pour qui câble le J7 sans y repenser : `Loader` est PARTAGÉ par tous les onglets d'un même moteur, pas un par onglet — une requête de l'onglet B attend que celles de l'onglet A soient servies, même sans lien entre elles. | J7. |

## 8. Le tour de correction final (22 août 2026)

Cinq relecteurs indépendants, une tranche chacun, sur `9a6b5b3..751c082` : **5 Critical,
12 Important**, tous corrigés au même tour. Le constat qui vaut d'être retenu au-delà de ce
jalon : **trois fois, un défaut réel s'est révélé accompagné de la sonde censée le couvrir,
aveugle par construction**. Quand un critère d'acceptation passe, se demander ce que sa sonde
ne peut PAS voir.

Le détail — par constat, ce qui a changé, la commande, sa sortie, et pour chaque sonde
réparée la démonstration ROUGE-puis-VERTE — est dans
`.superpowers/sdd/2026-08-21-navigateur-j1-fenetre-et-tuyau/final/fix-report.md`, à côté des
cinq rapports de tranche.

---

*Les §1 à §8 sont tenus par la tâche 12 du plan
`2026-08-21-navigateur-j1-fenetre-et-tuyau`. Ils décrivent l'état à la fin du jalon 1 ; ce qui
suit les met à jour sans les réécrire.*

---

## Jalon 2 — « l'arbre, et une page qui se lit » (1er septembre 2026)

**État : le jalon 2 est livré.** Un `.html` local s'ouvre dans le Navigateur et **se lit** —
titres, paragraphes, listes, `blockquote`, `pre`, emphase — et ses liens se suivent **au clic**.
Le tokeniseur a ses 77 états, le DOM est une arène à poignées dont `Mutation` est la porte
d'écriture unique, `<script>` **suspend l'analyseur pour de vrai** (sans exécuter quoi que ce
soit) et le dit à l'écran, le pont d'objet hôte existe, et l'historique (`<`, `>`, F5)
fonctionne. Treize tâches (0 à 12).

⚠️ **Et ce qu'il ne fait toujours pas, dit ici parce qu'on l'a promis à l'ouverture** : le
navigateur **lit** des pages, il ne les **peint** pas. Aucune couleur, aucune image, aucune
feuille de style, **aucun script exécuté**. Une page du web réel s'affiche en noir et blanc,
sans colonnes. Le mode lecture n'est pas jetable — il reste le repli pour `text/plain`, la base
de l'arbre d'accessibilité, et le rendu du jour où la mise en page rendra les armes. **La
première vraie page en couleurs, c'est le jalon 4** ; l'objet du jalon 3 est d'y arriver avec
chaque couture de celui-ci **enfin appelée**.

**Documents amont du jalon 2 :**
1. `docs/superpowers/specs/2026-08-23-jalon-2-navigateur-design.md` — la spec du jalon.
2. `docs/superpowers/plans/2026-08-27-navigateur-j2-larbre.md` — le plan, treize corps.
3. `.superpowers/sdd/2026-08-27-navigateur-j2-larbre/task-12-report.md` — le rapport de mesure
   de la tâche 12 (celle qui a écrit ces sections), avec chaque commande et chaque sortie.

---

## 9. Bilan du jalon 2 — mesuré, pas cité

⚠️ **Aucun compte de tests n'est écrit nulle part** dans le code, les scripts ou la CI : le
critère est « zéro échec ». Le bilan du jalon 1 avait divisé une trame de **terminal entier**
par un compte de cellules de **contenu seul** et annoncé **1,30×** au lieu de **1,00×**. Les
commandes ci-dessous sont celles à **rejouer**, jamais des chiffres à recopier.

| Mesure | Valeur (1er septembre 2026) | Commande |
|---|---|---|
| Tâches | **13** (0 à 12) | `ls .superpowers/sdd/2026-08-27-navigateur-j2-larbre/task-*-brief.md \| wc -l` |
| Cas de test, total dépôt | **1 855** | `grep -ch '^TEST(' tests/*.cpp \| awk '{s+=$1} END {print s}'` |
| Cas ajoutés par ce jalon | **276** (1 855 − 1 579) | la même commande sur un `git archive ded33ea` déplié dans `/var/tmp/essai_bal` |
| Suite, Release | **1 855 cas, 0 en échec**, **38,6 s** | `./build-release/termos_tests` |
| Suite, ASan/UBSan | **1 854 cas, 0 en échec**, **3 min 35 s**, 0 rapport sanitizer | `./build-debug/termos_tests` |

⚠️ **1 855 EN RELEASE, 1 854 SOUS ASan, ET L'ÉCART EST VOULU** :
`web_html_input_stream_a_consumed_insertion_point_never_underflows` est sous `#ifdef NDEBUG`.
Il éprouve ce que fait la compaction **quand l'`assert` du théorème de stabilité n'existe pas**
— c'est-à-dire dans le binaire livré, et seulement là. En Debug l'`assert` mord, et c'est
exactement ce qu'on veut : la violation y est nommée **là où elle naît**.
| Fuzz du tokeniseur, Release | **1 000 000 itérations, 0 plantage**, 99 s | `TERMOS_FUZZ_ITERS=1000000 TERMOS_TEST_TIMEOUT_MS=900000 ./build-release/termos_tests web_html_fuzz_` |
| Fuzz du tokeniseur, ASan/UBSan | **100 000 itérations, 0 plantage, 0 fuite**, 12 min 31 s | même commande sur `build-debug`, `TERMOS_FUZZ_ITERS=100000` |

⚠️ **`TERMOS_TEST_TIMEOUT_MS` N'EST PAS FACULTATIF SUR LA LIGNE DE FUZZ.** Le superviseur de
délai du harnais coupe à **30 000 ms** par cas ; à un million de tirages le fuzz met ~99 s et
**échoue sur le délai, pas sur une propriété** — `FAIL … timeout : le cas n'a pas rendu la main
en 30000 ms`. Un lecteur pressé lirait ça comme un défaut du tokeniseur.

### Mutations — la campagne du jalon

| | Campagne du jalon | Campagne de discrimination (deux gardes différées de la tâche 2) | Total |
|---|---|---|---|
| Mutations jouées | **23** | **2** | **25** |
| … mortes au premier tour | **21** | **1** (M21) | **22** |
| … survivantes devenues des cas | **1** (M11bis) | **0** | **1** |
| … équivalences déclarées sur place | **0** | **0** | **0** |
| … formes invalides (`-Werror`), reformulées puis mortes | **1** (M19) | **1** (M22) | **2** |
| Rejeu après correctifs | **2 réellement rejouées** (M11bis, M19) ; les 21 autres étaient déjà mortes au premier tour | **2 jouées, 2 mortes** | **25 mortes, 0 survivante** |

⚠️ **CETTE TABLE EST LA SEULE DU DOSSIER SANS COMMANDE**, alors que le §9 se clôt sur « chaque
case porte la commande qui l'a produite ». La campagne vit dans `/var/tmp/campagne_j2.py`
(non suivi par git, comme `tools/mutation.py` l'ordonne : on COPIE l'outil et on remplit `M`).
La forme rejouable est :

```
cd <racine du depot> && DRY=1 python3 /var/tmp/campagne_j2.py     # 0 a corriger sur 25
cd <racine du depot> && python3 -u /var/tmp/campagne_j2.py > /var/tmp/campagne.log
```

⚠️ **ET « 25/25 » SE LIT « LES 25 CHOISIES SONT MORTES », JAMAIS « RIEN NE SURVIT ».** Le
rapport de la tâche 12 l'admet déjà pour `tokenizer.cpp` et `tree_builder.cpp` ; la revue finale
a ajouté qu'aucune mutation ne visait `html_page.cpp` sur le chemin de redémarrage d'encodage,
ni `wire.cpp`, ni la table des titres de `reading_mode.cpp`. **Cinq mutations fraîches dans ces
zones : 4 mortes, 1 survivante** (`html_page.cpp`, `if (restarted_) return;`) — et **2 des 4
mortes l'ont été par un cas AUTRE que celui qui les nomme**. Les trois défauts de test qui en
sont sortis sont corrigés à la vague de correction finale.

- **M11bis — `resume_after_script()` ne revalide plus la pile d'éléments ouverts.** Seule
  survivante réelle, et un **vrai trou de test** : la méthode
  `TreeBuilder::revalidate_open_elements()` avait son cas direct depuis la tâche 6, mais **son
  appel** depuis le chemin de reprise n'en avait aucun. Devenue le cas
  `web_html_parser_resuming_drops_the_open_elements_that_died_meanwhile` — qui suspend sur un
  `<script>`, tue un élément ouvert **par la porte** (`Mutation::destroy()`, exactement le verbe
  que `DomHost` prêtera au script au J3), puis reprend.
  ⚠️ **Et il a fallu deux rédactions**, parce que le commentaire de
  `revalidate_open_elements()` (`tree_builder.cpp`) affirme « retirer un élément détache tout
  son sous-arbre, donc tout ce qui est au-dessus de lui dans la pile est mort aussi ».
  **C'est faux** : `Mutation::destroy()` écrit noir sur blanc « LES ENFANTS SURVIVENT,
  DÉTACHÉS ». Tuer un ancêtre laisse donc le **sommet** de la pile VIVANT, et le balayage —
  qui s'arrête au premier vivant en partant du sommet — ne dépile rien. La première version du
  cas, écrite sur cette phrase, était **verte avec l'appel retiré comme sans lui**. Le cas final
  tue le sommet.
- **M19 — `clamp_title(brut)` → `std::string(brut)` NE COMPILE PAS.** `clamp_title()` vit dans
  un espace de noms **anonyme** ; la priver de son unique appelant déclenche
  `-Werror=unused-function`. Ce n'est **pas une survivante**, c'est une mutation **invalide** —
  la distinction que le harnais exige. Reformulée en mutant le **corps**
  (`return std::string(t.substr(0, n));` → `return std::string(t);`), elle est **morte**.
- **M21 / M22 — les deux gardes que la tâche 2 déclarait « que rien ne discrimine ».** Elles
  n'étaient **pas** des équivalences, juste des trous : `if (child == parent) return false;`
  (`insert_before()`) est la **seule** garde qu'un nœud SANS ENFANT inséré sous lui-même
  rencontre — la remontée `is_ancestor_or_self()` n'est tentée que si `child` a un enfant — et
  sans elle le nœud devient son propre parent, donc `Document::child_named()` et
  `ReadingModeBuilder::gather()` bouclent **pour toujours** (aucun des deux ne consulte
  `Interrupt` : ni `Halt::Stopped`, ni le budget de 100 ms, ni le superviseur du harnais ne
  s'appliquent). Et la moitié `it->second == n` de `Mutation::forget_id()` protège l'entrée du
  **premier arrivé** quand un second élément porte le même `id` : sans elle, détruire le
  doublon rend le premier — vivant — **introuvable** par `element_by_id()`, donc un lien
  `#ancre` défile à zéro. Deux cas neufs dans `tests/test_web_dom.cpp`, les deux mutants
  meurent.
  ⚠️ **M22 dans sa première forme ne compilait pas non plus** (`-Werror=unused-parameter` sur
  `n`) — deux mutations sur vingt-cinq, soit **8 %**, ont d'abord été des formes **invalides**.
  C'est un taux à connaître avant d'écrire « survivante ».
- ⚠️ **Aucune mutation ne visait `tokenizer.cpp` ni `tree_builder.cpp`.** La prédiction du §16.4
  du plan — « taux de mise à mort proche de 100 % dans le tokeniseur, bas dans `TreeBuilder`,
  où la récupération d'erreur a des branches équivalentes par construction » — **n'est donc ni
  confirmée ni infirmée par cette campagne**. Dit ici plutôt que laissé croire.

### Deux comptes que le plan rendait douteux, recomptés

| Ce que le plan écrit | Ce que la mesure dit |
|---|---|
| « les **37** sites `layout(` de `test_web_page.cpp` » (§5.1 de la spec, table des treize tâches) | **37 est le compte de la CHAÎNE**, à `ded33ea` : `grep -o 'layout(' → 37`, `grep -o '\.layout(' → 29`, et **8** occurrences sur des lignes de commentaire (29 + 8 = 37, sans reste). **Le plan avait raison sur le nombre et flou sur ce qu'il comptait.** Aujourd'hui, après le jalon : **53** / **45** / **8**. |
| « **neuf sur onze** » (§8.4 : les verbes de `Mutation` qui ont un appelant de production au J2) | **NEUF SUR ONZE, VÉRIFIÉ — le plan a raison.** `create_element`, `create_text`, `create_comment`, `create_doctype`, `insert_before`, `set_attr`, `append_data` (les sept de `TreeBuilder`), plus `clear_children` (`html_page.cpp:125`, redémarrage d'encodage) et `remove` (appelé **en boucle par** `clear_children`). Les deux restants sont `set_data` et `destroy`, dont l'unique appelant est `host.cpp` — **mort en bloc**, faute de constructeur de production pour `DomHost`. |

⚠️ **Et le brief de la tâche 12 se trompait ici** : il annonçait « c'est **huit** sur onze »
au motif que le redémarrage d'encodage ne donne pas d'appelant à
`revalidate_open_elements()`. C'est exact **et hors sujet** :
`revalidate_open_elements()` est une méthode de `TreeBuilder`, **pas un des onze verbes de
`Mutation`**. La retirer du compte des verbes n'y change rien.

### Bande passante — CONTENU SEUL, 100×36, imputation `bytes_par_rangee()`

**Les deux fixtures portent LE MÊME TEXTE**, l'une en `text/plain`, l'autre balisée en
`h1`/`p`/`ul`/`blockquote` — c'est ce qui fait de leur rapport la mesure du **coût du mode
lecture**, et non celle de deux documents différents. Fabriquées par
`python3 tools/mesure_bande_passante.py --fabrique-j2`.

| Fixture | Trame entière | Contenu seul (rangées 3..38) | o/cellule (3 600 cellules) |
|---|---|---|---|
| `text/plain`, repeint complet | 7 649 o | **5 890 o** | **1,636** |
| `text/html` (mode lecture), idem | 8 622 o | **6 863 o** | **1,906** |
| **rapport html / plain** | — | 6 863 / 5 890 | **1,165×** (≈ **1,17×**) |

⚠️ **MÊME GÉOMÉTRIE, MÊME IMPUTATION, MÊME CHEMIN DE CODE** (option `--page`, ajoutée par cette
tâche) : c'est la **seule** raison pour laquelle ce rapport veut dire quelque chose. Le rapport
se rapporte **avec ses deux numérateurs et ses deux dénominateurs** ; un facteur nu ne se
vérifie pas.

Contre la référence simulée du §11 (1,63 o/cellule, contenu seul) : `text/plain` = **1,00×**,
`text/html` = **1,17×**. Le mode lecture coûte ~17 % d'octets de plus par cellule que le texte
brut — puces, filets de citation, retraits et attributs de gras, tous des transitions SGR ou
des glyphes non-ASCII de plus.

```
python3 tools/mesure_bande_passante.py --fabrique-j2
python3 -u tools/mesure_bande_passante.py --page /var/tmp/termos_j2_mesure.txt
python3 -u tools/mesure_bande_passante.py --page /var/tmp/termos_j2_mesure.html
```

### Les deux constantes du §7.6

| | |
|---|---|
| `kFeedSlice` (`html_page.hpp:219`) | **512 octets**, **MESURÉ** — `TERMOS_MESURE_FEEDSLICE=1 TERMOS_TEST_TIMEOUT_MS=300000 ./build-release/termos_tests web_html_feedslice`. 10 passes × 4 formes de document × 6 tailles de tranche. **Rapportés séparément, jamais moyennés** : à 512, total **240,6 – 498,5 ms** (prose+entités), **264,0 – 407,2** (`<style>` seul), **52,2 – 121,1** (balise à milliers d'attributs), **54,6 – 75,5** (commentaire seul). **Pire intervalle entre deux `Interrupt::poll()` : 0,21 – 4,83 ms** à 512. |
| … et ce que le tranchage achète | À **tranche 0** (aucun tranchage), le pire intervalle passe à **16,02 – 58,22 ms** sur les quatre formes. C'est ça, l'effet de `kFeedSlice` : pas le débit — il est du même ordre — mais la **latence de réponse au geste**. |
| Le cas de garde du budget | `web_html_feedslice_holds_the_hundred_millisecond_budget` : total **~92 – 102 ms**, pire intervalle **~1,0 – 1,2 ms**. |
| `kMaxWrittenBytes` (`input_stream.hpp:139`) | **8 Mio, NON MESURÉ, NON MESURABLE AU J2** — aucun producteur d'écriture (`document.write` n'a pas d'appelant avant `web/bind`, J3). **Ne pas le citer comme un fait** : le premier relevé de `kMaxFileBytes` avait gravé « 230,0 ms » comme un fait alors que c'était du bruit. |

### Le plafond de profondeur, et le résidu quadratique qu'il ne ferme pas

Le plafond de profondeur de l'arbre (`TreeBuilder::kMaxProfondeur`, **256**, `tree_builder.hpp:171`)
borne `point_d_insertion()` (`tree_builder.cpp:71-74`) : au-delà de 256 niveaux, l'élément
excédentaire est rattaché à l'ancêtre du plafond plutôt qu'à `current()`. Documenté sur place,
mesuré : sans lui, une chaîne de profondeur *n* coûtait *n²/2* pas dans `Mutation::touch()`, et
60 Ko de `<b>` imbriqués valaient 3,4 s. **Ce plafond borne la PROFONDEUR de l'arbre ; il ne
borne pas la TAILLE de la pile `open_` du constructeur d'arbre.**

⚠️ **`TreeBuilder::close_open()` (`tree_builder.cpp:125`) balaie toute la pile `open_` depuis le
sommet à chaque appel**, jusqu'à trouver le nom cherché ou une borne de portée
(`is_scope_boundary()`, `tree_builder.cpp:37-41`) — et le correctif ci-dessus a **délibérément**
laissé cette pile non tronquée : plafonner le point d'insertion ne plafonne pas `open_.size()`.
Un document qui empile des éléments qui ne sont NI une borne de portée NI le nom cherché
(typiquement une longue chaîne de `<b>`, suivie de balises `<p>`/`<li>` qui déclenchent la
RÈGLE 3 et appellent `close_open()`) reste donc **quadratique** dans le nombre de balises,
indépendamment de la profondeur réelle de l'arbre.

Mesuré par la re-revue finale : **560 Ko → 48 s**, pire intervalle entre deux consultations
d'`Interrupt` **82 ms et croissant**. Le budget de 100 ms du §14.3 du maître (spec
`docs/superpowers/specs/2026-08-21-navigateur-design.md`, ligne 879 : « une page synthétique
qui occupe 10 s doit s'arrêter en moins de 100 ms ») cède donc vers **1,1 Mo** — très loin
sous les **8 Mio** de `Loader::kMaxFileBytes` (`loader.hpp:152`), la borne d'entrée censée
protéger ce chemin.

Deux nuances qui comptent : c'est **arrêtable** (`Stop` aboutit — le budget cède plus tôt que
prévu, ce n'est pas un gel) et c'est **préexistant** — la vague de correction ne l'a pas causé,
elle l'a **révélé** en retirant ce qui le masquait ailleurs dans ce même fichier.

### Les outils, éprouvés contre une réponse connue

⚠️ **Trois outils de vérification de ce projet ont été pris en défaut, chacun à son tour. C'est
le motif, pas l'accident.**

| Outil | Épreuve | Résultat |
|---|---|---|
| `couches.py --strict` | l'arbre | **0 arête interdite**, 1 exemption nommée (`web/renderer → daemon`, `Journal`) |
| `couches.py --essai` | trois violations fabriquées, cinq témoins négatifs | **rc = 0**, et l'arête **R-C1** est nommée avec **sa raison** — voir le §10 |
| `atteignabilite.py --racine <retrait connu>` | `element_by_id()` privée de son unique appelant de production (`HtmlPage::row_of_fragment()`) | **`element_by_id` ressort : OUI** (30 lignes contre 29 sur l'arbre intact) |
| `balayage.py` | référence `ded33ea` vs arbre | **19 → 30 candidats. 13 candidats NEUFS**, tous des orphelines **déclarées sur place**. Le critère est « aucun candidat neuf **non déclaré** », **jamais « aucun candidat »** |
| `nm … \| grep _GLOBAL__sub_I_ \| grep web` | l'archive de production | **vide : OUI** (et **0** constructeur global dans toute l'archive) |
| `verif_navigateur.py` | le vrai bureau | **bureau réel INTACT, même pid (874402)**, avant et après |

```
python3 tools/couches.py --strict ; python3 tools/couches.py --essai
python3 tools/atteignabilite.py
python3 tools/atteignabilite.py --racine /var/tmp/essai_atteignabilite
python3 -u tools/atteignabilite.py --essai            # L'AUTO-EPREUVE, la seule
                                                      # qui porte un TEMOIN NEGATIF
python3 tools/balayage.py | tail -1
nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep web
python3 -u tools/verif_navigateur.py
```

⚠️ **`--essai` MANQUAIT DE CETTE LISTE, ET IL ÉTAIT ROUGE.** Cette section s'intitule « les
outils, éprouvés contre une réponse connue » et n'éprouvait `atteignabilite.py` que par un
retrait **ad hoc** ; sa propre auto-épreuve — la seule qui porte un **témoin négatif** — n'avait
jamais été lancée au moment où le dossier affirmait avoir éprouvé les outils. Elle échouait,
avec un message qui **accusait l'outil** d'un défaut qu'il n'avait pas : l'ancre gardait la
chaîne `interrupt_->reset();` (compte 2) pendant que la tâche 11 ajoutait un troisième site
écrit `in.reset();`. **Un garde qui surveille un TEXTE en annonçant surveiller une PROPRIÉTÉ**
— la façon exacte dont `balayage.py` a menti deux fois, une troisième fois ici. Corrigé à la
vague de correction finale.

---

## 10. Les pièges du jalon 2 — ce qu'ils ont coûté

### Le motif du jalon, en une phrase : **le plan portait les bogues, pas seulement les oublis**

**Douze tâches sur douze ont trouvé de vrais défauts dans leur propre brief** — jusqu'à **six**
pour une seule. Et ces défauts n'étaient pas des imprécisions de prose : **le plan livrait du
code faux**. Trois **Critical** à la tâche 2 vivaient dans `mutation.cpp` et
`reading_mode.cpp`, **les deux fichiers que le brief donnait verbatim** ; la tâche 8 a trouvé
un défaut d'**ordre du texte visible à l'écran** ; la tâche 11, **trois pointeurs pendants**
confirmés par ASan. **Un brief qui fournit du code ne dispense pas de l'écrire : il déplace
seulement l'endroit où les bogues entrent.**

### Six affirmations chiffrées fausses, dans des endroits qui font autorité, **avec du code juste**

C'est le second motif, et il est plus insidieux que le premier : **à chaque fois, le code était
correct et c'est le CONSTAT qui mentait**. Deux de ces six étaient des **artefacts
d'instrument** :

1. **`gcov` surcompte** des étiquettes qui partagent un bloc de base.
2. **`objdump` étiquette** un appel interne du nom de la fonction englobante.
3. **`atteignabilite.py` nomme des fonctions parfaitement vivantes** quand le compilateur les a
   **inlinées** : la section d'origine reste vide et `--gc-sections` la jette. **Sept des 29
   lignes** de la sortie du 1er septembre étaient de cette nature — **presque un quart**. Angle
   mort désormais **écrit dans la docstring de l'outil**, avec la liste mesurée et la méthode de
   tri, parce qu'il avait été redécouvert **quatre fois**.
4. Une **explication qui sonnait experte** et était entièrement fausse.
5. **Une citation inventée** (voir ci-dessous).
6. **Le brief de la tâche 12 lui-même**, qui « corrigeait » le « neuf sur onze » du §8.4 en
   « huit » — voir le §9.

⚠️ **La leçon opératoire** : quand un outil et le code se contredisent, **c'est l'outil qu'il
faut éprouver d'abord**, contre une réponse connue. C'est exactement ce que
`couches.py --essai` et `atteignabilite.py --racine <retrait connu>` existent pour faire.

### La citation inventée — et le piège de sa vérification

Le rapport de la tâche 11 justifiait son correctif d'historique en écrivant que « le §7 du même
document maître exige déjà "pas de relance automatique" **et un chrome qui ne ment jamais sur
ce qu'il fait** ». **Vérifié : le §7 ne parle que du redémarrage automatique du processus moteur
après un crash** (`RestartBudget`), et la formule « chrome qui ne ment jamais » **n'existe nulle
part** — ni dans les deux specs, ni dans ce dossier. Le fond du correctif était juste ; la
citation était **une extrapolation habillée en référence**. Retirée, remplacée par ce qui le
justifie vraiment : la **mesure** (`back.size() == 2` après un seul F5) plus un **jugement de
conception assumé**, dit comme tel, dans le commentaire de `renderer.cpp`.

⚠️ **Et la vérification elle-même a un piège, payé sur ce tour** : `grep -n "pas de relance
automatique"` sur la spec maîtresse rend **zéro ligne** — la formule est **coupée par un retour
à la ligne** (`…, pas` / `de relance automatique.`). Conclure « elle n'existe pas » aurait été
un second constat sourcé et faux, exactement du genre qu'on corrigeait. **Chercher sur le texte
entier, espaces blancs indifférents**, jamais ligne par ligne :

```
python3 -c 'import io,re; t=io.open("docs/superpowers/specs/2026-08-21-navigateur-design.md",
  encoding="utf-8").read(); print(len(re.findall(r"pas\s+de\s+relance\s+automatique",t)),
  len(re.findall(r"ne\s+ment\s+jamais",t)))'
-> 1 0
```

### La délégation de contexte du mode lecture — trois listes perdaient leur puce

`ReadingModeBuilder::context_of()` déléguait le « self-check » d'un `<li>` mixte (son marqueur)
à son premier enfant filtré **uniquement si cet enfant était une course de texte**. Trois formes
parfaitement ordinaires perdaient donc leur puce **en silence** :
`<li><pre>code</pre></li>`, `<li><h1>…</h1></li>`, et le `<li>` extérieur d'une liste imbriquée
**sans texte nu devant** (`<li><ul>…</ul></li>`). Le critère de fin écrit du jalon est « un
`.html` local se lit : titres, paragraphes, **LISTES** » : **une liste sans puce en est un
échec, pas un point de style.**

Le correctif est une **chaîne de délégation** qui ne regarde plus la nature de l'enfant et
**cumule** les contributions propres de ses maillons (`<li><pre>` garde le verbatim **et**
reçoit la puce), plus une rangée de **marqueur seul** quand un `<li>` n'a aucun glyphe à lui.
⚠️ **Le parent qui délègue ne garde plus son marqueur** : sans ce **transfert**, la puce
compterait deux fois dès que `build_block()` produit une rangée pour un `<li>` mixte.

### L'historique : le même défaut sur deux chemins, corrigé une fois sur deux

La tâche 11 a câblé `same_url()` dans la branche `Navigate` (F5, `[Recharger]`) **et nulle part
ailleurs**. `activate_link()` — le clic sur un lien — poussait encore **inconditionnellement**
sur `back` : un lien vers l'URL **déjà affichée** empilait un doublon, et le `<` qui suit
**rechargeait la même page** au lieu de revenir. Même symptôme, autre chemin, non couvert par
le correctif. ⚠️ **Un correctif de cette famille se cherche sur TOUS les chemins qui touchent
la même pile**, pas seulement sur celui qui a produit le rapport de bogue.

### `first_grid(decode_back(x))` — le pointeur pendant qui revient

`first_grid()` rend un pointeur **dans** le vecteur qu'on lui passe. Écrit
`first_grid(decode_back(r))`, le vecteur est un **temporaire** détruit à la fin de l'expression
et le pointeur pend. **Trois occurrences à la tâche 11, deux de plus à la tâche 12**, toutes
mordues par ASan (`heap-use-after-free`) et **jamais** par la Release. Nommer le vecteur.
⚠️ **Corollaire** : les formes `CHECK(first_grid(decode_back(s)) == nullptr)` qui subsistent
sont sûres — elles ne déréférencent rien.

### `SIGSTOP`, `-Werror`, et le reste, déjà au §4

Les pièges du jalon 1 (§4 de ce dossier) valent tous encore. Deux ajouts :

- **`grep` sur une seule ligne ne prouve pas une absence** dans un document dont les
  paragraphes sont repliés à 95 colonnes. Voir la citation inventée, ci-dessus.
- **La sortie brute d'`atteignabilite.py` n'est pas une liste d'orphelines.** Le tri manuel est
  obligatoire, et son sens est écrit dans l'outil.

---

## 11. L'inventaire des orphelines, recompté (jamais cité)

⚠️ **Le compte de marqueurs N'EST PAS le compte d'entrées, et confondre les deux est la
première façon de se tromper ici.** Le §15.1 de la spec du jalon liste **treize entrées** ;
plusieurs d'entre elles couvrent **plusieurs symboles** (l'entrée n° 1 à elle seule nomme cinq
choses). Le recensement par `grep` compte des **paragraphes**, pas des entrées.

| Mesure | Valeur | Commande |
|---|---|---|
| Paragraphes « ORPHELINE DÉCLARÉE » dans `src/web/` | **21** | `grep -rn "ORPHELINE DÉCLARÉE" src/web/ \| wc -l` |
| … et dans `tests/` (les deux entrées qui sont des **branches**) | **2** | `grep -rn "ORPHELINE DÉCLARÉE" tests/ \| wc -l` |
| Entrées du §15.1 couvertes | **13 sur 13** | lecture croisée, ci-dessous |
| **Quatorzièmes** trouvées et **déclarées** | **5** | idem |
| Symboles nommés par `atteignabilite.py` | **29** | `python3 tools/atteignabilite.py` |
| … artefacts d'**inlining** (un appelant de production vivant existe) | **7** | tri manuel, méthode dans la docstring de l'outil |
| … suffixés `_for_tests` (convention du dépôt) | **4** | idem |
| … réellement inatteignables | **18** | idem |
| … **sans explication** | **0** | idem |
| Paragraphes **retirés** parce que l'appelant est arrivé | **1** (`Mutation::create_comment()`) | voir ci-dessous |
| Épreuve du retrait connu | **`element_by_id` ressort : OUI** | `atteignabilite.py --racine /var/tmp/essai_atteignabilite` |

### Ce que le recompte a corrigé

1. **`Mutation::create_comment()` — paragraphe RETIRÉ.** Son texte portait l'exigence explicite
   « CE COMMENTAIRE DOIT ÊTRE RETIRÉ à la tâche 6 » ; l'appelant
   (`TreeBuilder::on(const CommentToken&)`, `tree_builder.cpp:219`) **est bien arrivé à la
   tâche 6**, et le paragraphe était **resté**. C'est exactement le mode de pourrissement que la
   discipline existe pour empêcher.
2. **`InputStream::unconsume()` — paragraphe CORRIGÉ, pas retiré.** Il promettait un appelant
   « à la tâche 5, la référence de caractère » et exigeait son propre retrait ce jour-là. **La
   tâche 5 n'a produit aucun appelant** — la référence de caractère passe par `peek()` et
   `temp_`, jamais par un retour en arrière. **Une exigence de retrait datée d'une tâche qui n'a
   pas livré l'appelant se périme en silence** ; elle est remplacée par la vraie, sans date.
3. **Six entrées du §15.1 n'avaient AUCUN marqueur sur place** et ont reçu le leur : n° 4 (la
   classe `DomHost` entière), n° 5 (`Mutation::set_data`), n° 6 (`Mutation::destroy`), n° 9 (la
   branche « frontière de réseau » de `ParseStatus::NeedInput`), n° 10 (`PendingScript::src`),
   n° 11 (`Document::doctype()`), n° 12 (`PendingScript::element`).

### Les cinq **quatorzièmes** — déclarées, pas supprimées

Aucune n'est du code à supprimer ; chacune porte désormais son paragraphe.

| Symbole | Pourquoi elle n'était dans aucune liste |
|---|---|
| `InputStream::unconsume()` | son propre paragraphe le dit : « ELLE N'ÉTAIT DANS AUCUNE LISTE ». ⚠️ **Définie EN LIGNE dans l'en-tête** : `atteignabilite.py` ne la verra **jamais**. Le seul filet est le paragraphe. |
| La branche de compaction d'`InputStream::compact()` | « orpheline d'un genre particulier » : atteignable au J2 **seulement** sous `set_compact_at_for_tests()`. Son producteur de production est le J3/J5a. |
| `Document::Document()` (constructeur par défaut) | découverte **par l'outil**, pas par le plan. Le seul constructeur de production est `Document(Url)`. Appelant futur : `about:blank`, J4. |
| `HtmlParser::suspended()` | `HtmlPage::layout()` sait déjà qu'il est suspendu **par la valeur de retour** de `pump()`. Lecteur plausible : un diagnostic, J3+. |
| `HtmlParser::pending_script()` / `TreeBuilder::pending_script()` | les accesseurs du champ de l'entrée n° 12. Appelant : `bind::run_script()`, J3. |

### ⚠️ **`DomHost` n'a AUCUN constructeur de production — le défaut signature du projet, à
l'échelle d'une classe entière**

Rien, dans `src/`, n'écrit `DomHost h(doc)` : les seuls constructeurs vivent dans
`tests/test_web_host.cpp` et `tests/test_web_reentrance.cpp`. Le constructeur, **les cinq
virtuelles**, `set_write_hook()` et le helper `collect_text()` sont donc morts **en bloc** — et
c'est par **cette chaîne-là** que `Mutation::set_data()` et `Mutation::destroy()` restent les
deux verbes sur onze sans appelant vivant. **C'est planifié** (entrée n° 4 du §15.1, close par
l'oracle **O5**) **et c'est la plus grosse orpheline du jalon.** À surveiller si le J3 tarde :
plus la classe reste morte, plus sa surface publique risque d'avoir été conçue contre rien.

⚠️ **LA COMMANDE QUI ÉTAIT IMPRIMÉE ICI ANNONÇAIT « rien » ET RENDAIT UNE LIGNE** — un
**commentaire** (`src/web/dom/mutation.hpp`, le paragraphe d'orpheline déclarée de `destroy()`).
C'est le motif que le §10 documente lui-même (« sache ce que ton grep compte… une qui comptait
des **commentaires** en croyant compter du code »). L'affirmation de fond reste vraie ; c'est la
**sortie annoncée** qui était fausse, et le jour où `web/bind` écrira un vrai `DomHost h(doc)`
la commande rendrait **deux** lignes sans que le lecteur sache laquelle est la construction.
La commande ci-dessous compte des **constructions**, pas des mentions :

```
grep -rn "DomHost [a-z_]*(" src/ --include=*.cpp --include=*.hpp | grep -v "host.hpp\|host.cpp"
-> rien
```

### ⚠️ Un angle mort **supposé** qui n'en est pas un ici — et la mesure qui le dit

La doctrine du dépôt (et la docstring de l'outil, et le §15.3) donne **les cinq virtuelles de
`HostObject`** comme **l'exemple canonique** de ce qu'`atteignabilite.py` ne peut **pas** voir :
la vtable les référence même si personne ne les appelle. **C'est faux sur cet arbre**, et pour
une raison qui est exactement le défaut ci-dessus : la vtable de `DomHost` n'est référencée que
par son constructeur, qui est lui-même mort, donc `--gc-sections` **jette la vtable et les cinq
virtuelles avec elle**. **L'outil les nomme toutes les cinq**, plus le constructeur, plus
`collect_text()`. Le filet **O5** reste le bon filet — mais « hors de portée de l'outil » **ne
se cite pas ici : ça se mesure, et la mesure dit l'inverse.** Le jour où `web/bind` construira
un `DomHost`, l'angle mort redeviendra réel.

### Delta d'atteignabilité — comparé **par ENSEMBLES**, jamais par tailles

⚠️ **À la tâche 9, l'arbre et la référence faisaient tous deux 23 entrées avec 5 neuves et 5
disparues.** Comparer des tailles n'apprend rien.

⚠️ **ET CE TABLEAU A ÉTÉ FAUX, DE LA FAÇON EXACTE QUE LE PARAGRAPHE CI-DESSUS INTERDIT.** Il
annonçait « Référence : **31** entrées / Arbre : **29** / 0 neuve / **2 disparues**
(`element_by_id()`, `title()`) ». Le fichier de référence porte **29** lignes et ne contient
**ni** `element_by_id` **ni** `Document::title` : il a été **réécrit à la clôture** et vaut
exactement la sortie de l'arbre d'alors — le delta réel y était **0 / 0**. Le calcul d'origine
était juste **au moment où il a été fait** (`task-11-report.md` porte le `comm` avec ses 31
entrées et ses deux disparitions) ; c'est **l'artefact cité qui a été écrasé**, et
`.superpowers/` n'est pas suivi par git, donc il est **irrécupérable**. Le lecteur qui obéissait
au « recompter, jamais citer » obtenait `0 / 0 / 29` et n'avait aucun moyen de trancher.

**Le fichier de référence n'a PAS été réécrit une seconde fois** — l'écraser est ce qui a produit
le défaut. Il reste l'état de la revue finale, à **29** entrées, et le tableau ci-dessous est le
delta **contre lui**, à rejouer :

| | |
|---|---|
| Référence (`.superpowers/…/atteignabilite-reference.txt`, état de la revue finale) | **29** entrées |
| Arbre après la vague de correction finale | **30** entrées |
| **Disparues** | **1** : `dom::(anonymous)::collect_text()` |
| **Neuves** | **2** : `TreeBuilder::point_d_insertion()` et `ReadingModeBuilder::contient_un_bloc()` |

**Les trois sont des artefacts d'inlining**, l'angle mort n° 1 de l'outil (voir sa docstring),
et **aucune n'est une régression** :

- les deux **neuves** ont des appelants de production **dans leur propre unité de traduction**
  — `point_d_insertion()` en a quatre dans `tree_builder.cpp`, `contient_un_bloc()` trois dans
  `reading_mode.cpp` — donc GCC les incorpore et l'éditeur de liens jette la version hors-ligne ;
- la **disparue** est le sens INVERSE du même mécanisme, et c'est le piège de lecture : elle
  n'a PAS gagné d'appelant. `collect_text()` était **récursive**, ce qui empêchait GCC de
  l'incorporer et forçait une copie hors-ligne — donc une section à jeter, donc une ligne. La
  version itérative s'incorpore dans son appelant (lui-même mort), **plus aucune section n'est
  émise, et il n'y a plus rien à jeter**. `DomHost` n'a toujours aucun constructeur de
  production. **Une ligne qui disparaît de cette sortie ne veut pas dire « c'est vivant ».**

Une troisième neuve est apparue puis a été **retirée du code** plutôt que justifiée :
`ReadingModeBuilder::push_deco_str()` n'avait plus aucun appelant après la réécriture de
`make_row()` — c'est l'outil qui l'a vue, **pas le compilateur** (un membre de classe échappe à
`-Werror=unused-function`).

```
python3 -u tools/atteignabilite.py --travail /var/tmp/att | grep '^JETEE' | sed 's/^JETEE : //' \
  | LC_ALL=C sort > /var/tmp/att_now.txt
LC_ALL=C sort .superpowers/sdd/2026-08-27-navigateur-j2-larbre/atteignabilite-reference.txt \
  > /var/tmp/att_ref.txt
LC_ALL=C comm -23 /var/tmp/att_ref.txt /var/tmp/att_now.txt   # disparues
LC_ALL=C comm -13 /var/tmp/att_ref.txt /var/tmp/att_now.txt   # neuves
```

---

## 12. Ce qui reste ouvert à la fin du J2

⚠️ **Toute citation « fichier:ligne » est datée du commit qui l'a écrite.** Vérifier au `grep`,
jamais au `sed -n Np`.

⚠️ **ET CET AVERTISSEMENT NE COUVRAIT QUE LES §9 À §12 — PAS LES OUTILS, PAS LE PLAN, PAS LA
SPEC**, qui en portaient dix. `page.hpp:11` (l'include de `web/wire/wire.hpp`, la justification
même de R-C1) était devenu `page.hpp:13` : la citation était juste à `ded33ea`, `page.hpp` a
gagné deux lignes pendant le jalon, et elle vivait dans `tools/couches.py` (3 fois), dans le
plan (5 fois) et dans la spec — dont une fois sous la forme « (**vérifié**, `page.hpp:11`) ».
Le **fond** de R-C1 est intact ; c'est la citation qui a pourri. Toutes remplacées par une
citation **par contenu** (le nom du fichier, plus le `grep` qui le prouve) à la vague de
correction finale. **Une citation de ligne dans un document qui survit à son commit est une
dette, pas une précision.**

| Point | Pourquoi il n'est pas fait |
|---|---|
| **`DomHost` sans constructeur de production** (voir §11) | Entrée n° 4 du §15.1, close par O5. Son appelant est `web/bind`, J3. |
| **Le nettoyage de la table d'identifiants dans `destroy()`** n'est masqué que par le `alive()` d'`element_by_id()` ; deux mutants y survivaient à la tâche 2. Fuite annoncée au J3. | Porté au J3 par l'implémenteur de la tâche 2. |
| **`element_by_id()` peut rendre `kNullNode` pour un élément VIVANT** — si un élément **antérieur** a réservé le même `id` (premier arrivé garde la table, §8.3) et a été détruit depuis, la table garde une poignée morte et `alive()` la rejette au lieu de chercher le suivant. Résidu déclaré N-M3, tâche 2. | Aucun producteur au J2 : il faut un script pour détruire un élément pendant la vie d'une page. **Le J3 le rendra atteignable** — à corriger avec le point ci-dessus, même fichier, même cause. |
| **`revalidate_open_elements()` balaie depuis le SOMMET et s'arrête au premier vivant** — exact seulement si tuer un nœud tue ce qui est au-dessus de lui dans la pile. **`Mutation::destroy()` laisse les enfants VIVANTS, détachés.** Un nœud mort **au milieu** de la pile est donc possible, et il y resterait. | Aucun producteur au J2 (il faut un script). Le commentaire de la méthode affirme le contraire ; **il est faux et il est signalé ici**. À trancher au J3, avec le premier script qui retire un élément ouvert. |
| **Sous rafale continue de `Stop`** (un pair qui ne ferme jamais le socket), le document piétine sans converger. | Documenté à la tâche 1, porté à la tâche 7 (reprise incrémentale) : la reprise à deux grains fait qu'un `Stop` ne coûte qu'un tour, mais un `Stop` **par tour** reste un pied de nez que rien ne borne. |
| **La garde `restarted_` de `HtmlPage`** est une défense en profondeur qu'aucun test ne discrimine, déclarée telle avec sa mesure. | Retenue par la revue de la tâche 3. |
| **`balayage.py` indexe par nom NU** — et le J2 en donne une illustration nette : `Page::text_in_range` / `source_at`, orphelines déclarées n° 13, **ont DISPARU de sa liste** parce que `DisplayList::text_in_range()` porte le même nom nu et **a**, lui, un appelant. **Une disparition de sa liste n'est pas une preuve d'appelant.** | L'indexation qualifiée par classe est le correctif propre ; différé (outil transverse). |
| **Le fuzz du tokeniseur dépasse le délai par défaut du harnais** à partir de ~300 000 itérations. | `TERMOS_TEST_TIMEOUT_MS` est la manette ; écrit au §9 pour qu'on ne lise pas un `timeout` comme un défaut du tokeniseur. |
| **`apps/browser` : la liste blanche est désormais dans l'outil.** Le plan écrivait « `apps/browser → web/wire` **SEUL** » alors que `browser.cpp:15` inclut `web/url/url.hpp` **depuis le jalon 1**, et que `couches.py` n'interdisait que `web/engine`. **C'est la prose qui avait tort** : elle décrivait un état qui n'a jamais existé. `couches.py` porte maintenant une **liste blanche explicite** (`web/wire` + `web/url`, tout le reste de `web/` interdit à l'application), les deux specs sont alignées, et un module neuf sous `web/` (J3, J4) sera interdit **par défaut** plutôt qu'autorisé par oubli. | — |

---

*Les §9 à §12 sont tenus par la tâche 12 du plan `2026-08-27-navigateur-j2-larbre`. Le prochain
jalon qui touche `src/web/` ou `src/apps/browser/` doit relire au minimum ce fichier, son §6
(bilan du J1) et son §9 (bilan du J2) avant d'écrire la moindre ligne — et **les recompter,
jamais les citer**. Chaque case porte la commande qui l'a produite : elle est là pour être
rejouée.*
