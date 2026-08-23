# Reprise du navigateur — jalon 1 « la fenêtre et le tuyau »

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

*Ce document est tenu par la tâche 12 du plan `2026-08-21-navigateur-j1-fenetre-et-tuyau`.
Le prochain jalon qui touche `src/web/` ou `src/apps/browser/` doit relire au minimum ce
fichier et le §6 (bilan) avant d'écrire la moindre ligne — et le recompter, jamais le citer.*
