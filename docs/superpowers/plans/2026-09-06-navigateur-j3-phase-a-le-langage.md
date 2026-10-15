# Navigateur — jalon 3, phase A « le langage » — plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal :** à la fin de cette phase, `js::Vm::eval(u"…")` exécute le cœur d'ES5.1 — expressions,
instructions, fonctions et fermetures, portées réifiées, `with`, `eval` direct, exceptions —
**sans arbre, sans réseau, sans processus**, et les deux outils de couches prouvent que `web/js`
n'a creusé aucune arête interdite.

**Architecture :** `src/web/js/` est un module **hermétique** : il n'inclut rien de `web/` sauf
`web/engine/interrupt.hpp`. Trois passes séparées (`Lexer` → `AstParser` → `Compiler`) produisent
un `Chunk` de bytecode ; une **machine à pile** (`Vm`) l'exécute avec **un seul point de sûreté**
en tête de boucle, où se consultent l'interruption et la pression du tas. Le tas est un
**marquage-balayage précis, monde arrêté**, dont la seule collecte de l'exécution vit à ce point de
sûreté. Tout opcode qui doit exécuter du JavaScript **pousse une trame** au lieu de récurser.

**Tech Stack :** C++20, zéro dépendance, glibc/Linux. Cadre de test maison (`TEST`, `CHECK`,
`CHECK_EQ`, `REQUIRE`) de `tests/harness.hpp`. CMake globe `src/**/*.cpp` : **aucun module neuf
n'exige de toucher `CMakeLists.txt`**.

**Spec :** `docs/superpowers/specs/2026-09-05-jalon-3-javascript-design.md` — **l'autorité**. Ce
plan argumente depuis elle ; en cas de désaccord, c'est la spec qui fait foi et le plan qui a un
défaut. **Revue de la spec** : `docs/superpowers/notes/2026-09-06-revue-spec-j3.md` — ses
corrections D.2 sont portées dans les tâches qu'elles concernent, marquées « (D.2 mN) ».
**Spec maîtresse :** `docs/superpowers/specs/2026-08-21-navigateur-design.md`.
**Socle :** `main` à `104c823`, **1 855 cas au vert** en Release.

---

## Pourquoi un plan PAR PHASE, et ce qu'il ne contient pas

Le jalon compte trente et une tâches plus six pour le satellite `RegExp` (§25.2 de la spec). Ce
plan n'en couvre que **dix** — la phase A — et c'est délibéré : **au J2, treize tâches sur treize
ont trouvé au moins un défaut réel dans leur propre brief**, parce que le plan portait du code
écrit avant que le code dont il dépendait n'existe. Les phases B (bibliothèque), C (pont) et D
(défauts du J2) s'écrivent **contre les interfaces réellement livrées par celle-ci**.

**Convention de ce plan, à lire avant toute tâche.** Les **en-têtes** (`.hpp`) sont donnés **en
entier** : ce sont les contrats que les tâches suivantes consomment. Les **cas de test** sont donnés
**en entier** : ce sont les critères. Le **code d'implémentation** est donné en entier **là où il
porte un piège** (le point de sûreté, la destruction exacte, le rembobinage, la résolution de
portée) ; ailleurs — la tête de lecture d'un lexeur, la descente d'une grammaire connue — le plan
donne l'algorithme, la règle qui mord et le cas qui la prouve, et **l'implémenteur écrit le
corps**. Un corps de six cents lignes recopié dans un plan est un corps de six cents lignes que
personne n'a compilé.

⚠️ **Le code fourni par ce plan peut porter des bogues** — c'est la leçon n° 1 du J2. Le dire au
rapport **avec la commande qui le prouve**, jamais s'y conformer en silence.

---

## Global Constraints

- **Le namespace C++ est `sshos`** (`sshos::web::js`, `sshos::web::bind`). Délibéré. Ne jamais « corriger ».
- **Zéro dépendance externe.** C++20, glibc/Linux.
- **Ne jamais modifier `CMakeLists.txt`.** Tests **à plat** dans `tests/test_*.cpp` — le glob n'est
  **pas** récursif, un fichier en sous-répertoire est ignoré **en silence**.
- **`RLIMIT_NPROC = 0`** dans le moteur : **aucun fil**, sous aucun prétexte.
- **Aucun constructeur global** dans `src/web/` : tout `src/**/*.cpp` est lié **dans le démon**.
  Tables en `inline constexpr`, **tableaux C à taille déduite de l'initialisateur** (§6.3) ;
  défauts injectables en **statiques locales de fonction**.
- **`web/js` n'inclut RIEN de `web/` sauf `web/engine/interrupt.hpp`**, et `tests/test_web_js*.cpp`
  n'incluent ni `web/dom`, ni `web/html`, ni `web/paint`.
- **Noms interdits** dans `web/js` (§4.5 de la spec) : `Parser`, `run()`, `layout()`, `next()`,
  `kind()`, `type()`, `cell()`, `data()`, `at()`, `collect()`, `valid()`, `get()`, `set()`. Noms
  retenus : `cell_kind()`, `js_type()`, `as_cell()`, `units()`, `unit_at()`, `collect_garbage()`,
  `is_set()`, `jeton_suivant()`. **Tout nom public neuf** est vérifié à zéro occurrence hors de
  `src/web/js/` **à la tâche qui l'introduit** :
  `grep -rnw NOM src/ | grep -v '^src/web/js/' | wc -l   # -> 0`.
- **Aucune récursion C++ dans la machine.** L'analyseur descendant est récursif, **borné** par
  `js::kMaxNestingDepth = 256`. Le marqueur du tas utilise une **pile explicite**.
- **`[[nodiscard]]`** sur toute fonction dont ignorer le retour est un défaut.
- **Commentaires et documentation en français accentué ; commits en français sans accents** ;
  `\033`, jamais `\e`. Fin de message de commit :
  `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- **Orpheline déclarée** : toute méthode livrée sans appelant de production porte sur place un
  commentaire `⚠️ ORPHELINE DÉCLARÉE` nommant son futur appelant et exigeant le retrait du
  commentaire à son arrivée.
- **Règle de discrimination** : chaque garde a un cas qui **échoue sans elle**, vérifié en
  **retirant réellement la garde**. Restaurer ensuite par `git checkout -- FICHIER` **puis
  `touch FICHIER`** — jamais `cp -p`, qui garde la mtime et laisse `make` relier le mutant.
- **Opérations** : jamais de commande détachée (`&`, `nohup`) ; `/var/tmp`, jamais `/tmp` ; ne
  lancer **aucune** sonde ni démon ; regarder `/proc/loadavg` avant de conclure à un échec de délai.
- **Construction et suite** :
  `cmake --build build-release -j12 --target termos_tests && build-release/termos_tests`
  (Release), et la même chose dans `build-debug` (ASan/UBSan) **avant chaque commit de tâche**.
  Un seul cas : `build-release/termos_tests NOM_DU_CAS`.

## Review Focus

Les cinq entrées que la spec implique, qu'aucun cas « nominal » n'exerce, et qui mordraient le
premier utilisateur — chacune a son cas dans la tâche qui possède le code :

1. **Une source hostile courte qui fait exploser la récursion de l'analyseur** — `((((…))))` sur
   cent mille niveaux, ou `[[[[…]]]]`, ou `a=a=a=…`. Attendu : une **erreur d'analyse nommée**,
   jamais un SIGSEGV, y compris sous `-O0` + ASan. → tâche 5.
2. **Un script qui s'arrête au milieu d'une instruction qui a déjà exécuté du JavaScript** (une
   coercition `valueOf`) — attendu : la reprise **ne rejoue pas** l'effet de bord et **ne le perd
   pas**. → tâche 7.
3. **Une variable externe qui porte le nom d'une propriété d'`Object.prototype`** (`var toString`)
   — attendu : elle reste visible depuis une fonction imbriquée. → tâche 8.
4. **Une collecte qui survient au pire moment** — en mode torture, à chaque instruction —
   pendant qu'une coercition, un appel ou une exception est en vol. Attendu : aucun rapport ASan.
   → tâches 3 et 7 (la campagne entière rejouée en mode torture).
5. **Une boucle infinie, et un `Stop` qui tombe dedans** — attendu : `Interrupted` reprenable à
   l'instruction exacte, puis `Aborted` au budget, **jamais** un moteur qui ne rend pas la main.
   → tâche 7.

---

## Carte des fichiers de la phase A

```
src/web/js/value.hpp       Cell, CellKind, Type, Value — FEUILLE
src/web/js/value.cpp       strict_equals, to_boolean, to_int32, to_uint32
src/web/js/string.hpp/.cpp Str — UTF-16, un seul bloc
src/web/js/object.hpp/.cpp Obj, Arr, Fun, Env — propriétés, attributs, natures de maillon
src/web/js/heap.hpp/.cpp   Heap, Tracer, RootSource, WeakHolder
src/web/js/lexer.hpp/.cpp  Lexer — jetons, ASI, poll
src/web/js/ast.hpp         l'arbre jetable
src/web/js/ast_parser.hpp/.cpp  AstParser — descente bornée
src/web/js/opcode.hpp      Op, OpInfo, kOpInfo
src/web/js/chunk.hpp/.cpp  Chunk — code, constantes, lignes
src/web/js/compiler.hpp/.cpp    Compiler::compile()
src/web/js/frame.hpp       Frame
src/web/js/vm.hpp/.cpp     Vm, Step, Completion
src/web/js/js.hpp          façade : le SEUL en-tête de web/js que les tests incluent
tools/hermeticite.py       la preuve -MM (§4.7)
tools/couches.py           (modifié) règles js/bind, hors-web, essai_disque()
src/web/paint/reading_mode.cpp  (modifié, tâche 0)
tests/test_web_js.cpp  test_web_js_gc.cpp  test_web_js_lexer.cpp
tests/test_web_js_parser.cpp  test_web_js_vm.cpp
```

---

### Task 0 : retirer la rangée « ⟨script ignoré⟩ » du mode lecture

**Pourquoi en tête** (§19.3 de la spec) : au J3 cette rangée est **une affirmation fausse sur
chaque page scriptée**. Rupture planifiée, pas surprise.

**Files :**
- Modify : `src/web/paint/reading_mode.cpp:941-976` (la branche `(d) <script>` de `build_block()`)
  et le commentaire `:33-37`
- Modify : `tests/test_web_paint.cpp:1380-1445`, `tests/test_web_page.cpp:901-932`

**Interfaces :**
- Consumes : rien de neuf.
- Produces : un `<script>` propriétaire de bloc **ne produit aucune rangée**. La tâche 22 (phase C)
  y branchera la rangée de diagnostic `⟨JavaScript : …⟩`.

Recensement exact (§19.3) — `grep -rn 'script ignor' tests/` rend sept lignes ; **trois** cas
assertent la **présence** et deviennent rouges, **aucun golden** n'est touché (les quatre fixtures
de `tests/vectors/lecture/` ne portent pas de `<script>`, vérifié par
`grep -rln 'script' tests/golden/ tests/vectors/lecture/` → rc=1). ⚠️ **Ne PAS poser
`UPDATE_GOLDEN`** : il réécrirait huit fichiers que rien ne doit changer.

- [ ] **Step 1 : écrire le cas qui discrimine — il asserte le DÉGÂT, pas l'absence d'un mot.**
  Remplacer, dans `tests/test_web_paint.cpp`, les deux cas
  `web_paint_reading_mode_says_a_script_was_ignored_instead_of_hiding_it` et
  `web_paint_reading_mode_folds_the_ignored_script_row_instead_of_losing_it` par :

```cpp
// JALON 3, TÂCHE 0 : LA RANGÉE « ⟨script ignoré⟩ » DISPARAÎT (§19.3 de la spec
// du J3). Un <script> ne laisse AUCUNE trace dans le mode lecture tant que la
// tâche 22 n'y a pas branché la rangée de diagnostic. Le cas compare la page
// AVEC script à la MÊME page SANS : même hauteur, mêmes rangées. Asserter
// seulement l'absence de « script ignor » passerait aussi si le <script>
// laissait une rangée VIDE -- un trou dans la page, plausible et faux.
TEST(web_paint_reading_mode_leaves_no_trace_of_a_script) {
  Lu avec("<body><p>avant</p><script>var x = 1;</script><p>apres</p></body>", 60);
  Lu sans("<body><p>avant</p><p>apres</p></body>", 60);
  REQUIRE_EQ(avec.list().height(), sans.list().height());
  for (uint32_t y = 0; y < avec.list().height(); ++y) {
    CHECK_EQ(row_text(avec.list(), y), row_text(sans.list(), y));
  }
}
```

  Garder `web_paint_reading_mode_never_paints_the_body_of_a_script` et
  `web_paint_reading_mode_ignores_a_script_that_lives_in_the_head` **tels quels** (ils assertent
  une absence et restent verts ; le second retrouvera son sens à la tâche 22). Mettre à jour le
  commentaire d'en-tête `// TÂCHE 9 : <script> -- LA RANGÉE « ⟨script ignoré⟩ ».` en
  `// <script> -- AUCUNE RANGÉE DEPUIS LE J3 (tâche 0) ; LE DIAGNOSTIC ARRIVE À LA TÂCHE 22.`

- [ ] **Step 2 : lancer, constater le rouge.**
  `cmake --build build-release -j12 --target termos_tests && build-release/termos_tests web_paint_reading_mode_leaves_no_trace_of_a_script`
  Attendu : FAIL — la page avec script a **plus** de rangées (la déclaration).

- [ ] **Step 3 : vider la branche `(d)`.** Dans `build_block()`, remplacer le corps de
  `if (nom_owner && *nom_owner == "script") { … }` par :

```cpp
    if (nom_owner && *nom_owner == "script") {
      // (d) <script> : AUCUNE RANGÉE depuis le J3 (tâche 0). La déclaration
      // « ⟨script ignoré⟩ » du J2 était VRAIE au J2 et FAUSSE dès qu'un
      // moteur existe. La tâche 22 branche ICI la rangée de diagnostic
      // (⟨JavaScript : message⟩), lue dans un ScriptReport -- jamais dans le
      // DOM, dont la sérialisation canonique est comparée aux fixtures
      // html5lib (§19.2 de la spec du J3).
      r.rassemblement_fini = true;
    } else {
```

  Et le commentaire `:33-37` devient : « `<script>` est un propriétaire de bloc ORDINAIRE depuis
  la tâche 9 du J2, et il ne produit AUCUNE rangée depuis la tâche 0 du J3. Un `<script>` du
  `<head>` n'est pas visité (`block_owners()` part de `doc.body()`) ; la tâche 22 du J3 lui
  ajoute une passe réservée aux scripts en échec. »

- [ ] **Step 4 : vérifier que l'élément vide ne laisse pas une rangée blanche.** Relancer le cas.
  S'il reste rouge avec **une rangée vide de plus**, c'est que `build_block()` émet une rangée pour
  tout propriétaire même sans glyphe : remonter jusqu'à l'endroit qui pousse la rangée et le
  garder par `if (r.glyphes.empty() && nom_owner && *nom_owner == "script") return …;` — **et le
  dire au rapport avec la ligne exacte**. Attendu final : PASS.

- [ ] **Step 5 : le cas de page.** Dans `tests/test_web_page.cpp`,
  `web_page_html_a_page_with_two_scripts_finishes_its_layout` garde son discriminant **par délai**
  (son commentaire l'explique) et remplace sa fin (`bool vue … CHECK(vue);`) par l'assertion du
  **contenu dans l'ordre** :

```cpp
  // LE CONTENU, DANS L'ORDRE, ET RIEN D'AUTRE : aucune rangée de script.
  std::string tout;
  for (uint16_t y = 0; y < 20; ++y) {
    const std::string r = row_text(g, y);
    if (r.find_first_not_of(' ') == std::string::npos) continue;
    tout += r.substr(0, r.find_last_not_of(' ') + 1);
    tout += '|';
  }
  CHECK_EQ(tout, std::string("un|deux|trois|"));
```

  ⚠️ Si la page imprime aussi le titre ou des marges, ajuster la chaîne attendue **à ce que la
  page imprime sans script** — et le vérifier en retirant les deux `<script>` de la source : la
  chaîne doit être identique.

- [ ] **Step 6 : suite complète, Release puis ASan.** Attendu : 0 échec. Le compte de cas baisse
  de **1** (deux cas retirés, un ajouté).

- [ ] **Step 7 : commit.**

```bash
git add src/web/paint/reading_mode.cpp tests/test_web_paint.cpp tests/test_web_page.cpp
git commit -m "fix(paint): la rangee du script ignore disparait, elle est fausse des que le moteur existe

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 1 : les deux outils de couches — `couches.py` en règles, `hermeticite.py` neuf

**Pourquoi avant le code** : l'outil **avant** ce qu'il garde, sinon la première arête se creuse
pendant qu'on l'écrit. **Et chaque épreuve passe par le code qu'elle prouve** — la critique C1 de
la revue : le témoin `..` logé dans `essai()` ne traversait jamais `scan()`, où vit le trou.

**Files :**
- Modify : `tools/couches.py` (lu en entier avant d'écrire ce plan, 402 lignes)
- Create : `tools/hermeticite.py`

**Interfaces :**
- Produces : `python3 tools/couches.py --essai` (rc=0, neuf positifs, six négatifs, **deux sur
  disque**) ; `python3 tools/hermeticite.py [--essai] [--racine R] [--module web/js|web/bind]`
  (rc=0 succès, **rc=1 arête**, **rc=2 rien mesuré**).

- [ ] **Step 1 : les prédicats, câblés dans `refus()`.** Ajouter après `_browser_interdit` :

```python
# LES RÈGLES DU JALON 3 (§4.1 et §18.2 de la spec du J3). DES RÈGLES, PAS DES
# PAIRES : web/css (J4) et web/http (J5a) sont interdits PAR DÉFAUT, jamais
# autorisés par oubli -- la leçon que _browser_interdit() a coûté deux
# écritures.
_BIND_AUTORISE = {"web/js", "web/dom", "web/engine"}   # web/engine restreint par EN_TETES


def _js_interdit(a, b):
    """web/js n'inclut RIEN de web/ sauf les feuilles de web/engine, et n'est
    inclus QUE par web/bind. La seconde clause porte la MOITIÉ INVERSE
    (web/dom, web/html, web/paint, web/text -> web/js) : aucune paire n'est
    nécessaire."""
    if a == "web/js" and b.startswith("web/") and b != "web/engine":
        return True
    return b == "web/js" and a != "web/bind"


def _bind_interdit(a, b):
    """web/bind n'inclut que web/js, web/dom et les feuilles de web/engine, et
    n'est inclus QUE par web/engine. ⚠️ web/url N'Y EST PAS : il arrive par
    TRANSITIVITÉ (host.hpp -> document.hpp -> url.hpp), ce que -MM mesure et
    que cet outil, qui ne lit que les #include directs, n'a pas à autoriser."""
    if a == "web/bind" and b.startswith("web/") and b not in _BIND_AUTORISE:
        return True
    return b == "web/bind" and a != "web/engine"


# LA FERMETURE DU HORS-web/ VERS web/, EN RÈGLE (§18.2). Mesuré le 6 septembre
# 2026 : ONZE couches de src/ n'avaient aucune règle dans aucun sens (app, apps,
# client, common, input, main.cpp, pty, render, shell, vt, wm). Aucune
# n'inclut web/ aujourd'hui sauf les deux de la liste blanche.
_HORS_WEB_AUTORISE = {("apps/browser", "web/wire"), ("apps/browser", "web/url"),
                      ("main.cpp", "web/renderer")}   # sans elle, --strict ROUGE


def _hors_web_interdit(a, b):
    # ⚠️ LES COUCHES DE TESTS ("tests/web_js") NE SONT PAS VISÉES : elles ont
    # leur propre règle (_test_js_interdit) et incluent web/js LÉGITIMEMENT.
    return ((not a.startswith("web/")) and not a.startswith("tests/") and a != ".."
            and b.startswith("web/") and (a, b) not in _HORS_WEB_AUTORISE)


# LA BOUCLE daemon DEVIENT UNE RÈGLE : tout web/* sauf web/renderer (l'EXEMPTE
# nommée). L'ancienne énumération oubliait web/js et web/bind.
def _daemon_interdit(a, b):
    return a.startswith("web/") and b == "daemon" and a != "web/renderer"
```

  Ajouter les deux en-têtes restreints :

```python
EN_TETES[("web/js", "web/engine")] = {"web/engine/interrupt.hpp"}
EN_TETES[("web/bind", "web/engine")] = {"web/engine/interrupt.hpp"}
```

  Et dans `refus()`, après la branche `_browser_interdit` :

```python
        elif (_js_interdit(a, b) or _bind_interdit(a, b) or _hors_web_interdit(a, b)
              or _daemon_interdit(a, b)):
            out.append((f, a, b, inc, "arete interdite"))
```

  ⚠️ La boucle `for _module in (...): INTERDIT.add((_module, "daemon"))` **reste** (elle ne nuit
  pas) ; mettre à jour la docstring de `refus()` : « L'ORDRE DES TESTS » — elle annonce trois tests
  et la fonction en porte maintenant six.

- [ ] **Step 2 : le trou n° 1 — normaliser les `..` DANS `scan()`.** Dans `scan()`, juste après
  `m = INCLUDE_RE.search(ligne)` :

```python
                inc = m.group(1)
                # ⚠️ TROU N° 1 DU §18.3 DE LA SPEC DU J3 : "web/js/../dom/host.hpp"
                # rendait couche() == "web/js" == c_de, et l'arête était JETÉE par
                # le filtre c_de != c_vers AVANT que refus() voie le "..". On
                # garde l'include tel qu'écrit pour refus(), mais un ".." ne
                # passe JAMAIS le filtre de couche identique.
                c_vers = couche(inc)
                if c_de != c_vers or ".." in inc.split("/"):
                    aretes.append((rel, c_de, c_vers, inc))
```

  (et retirer les deux lignes qu'elle remplace).

- [ ] **Step 3 : le trou n° 2 — balayer `tests/`.** `scan()` gagne un second parcours, sur
  `os.path.join(racine, "tests")`, qui ne retient que les fichiers `test_web_js*.cpp` et rend des
  arêtes de couche source **`"tests/web_js"`**. Règle câblée dans `refus()` :

```python
def _test_js_interdit(a, b):
    """§18.3 n° 2 : la thèse « eval("1+2") se teste sans arbre » est un énoncé
    SUR LES TESTS. Un tests/test_web_js*.cpp qui inclurait web/dom pour « juste
    vérifier » ne faisait rien sonner."""
    return a == "tests/web_js" and b in ("web/dom", "web/html", "web/paint", "web/bind")
```

  `test_web_bind*.cpp` n'est **pas** balayé : il a le droit de tout voir.

- [ ] **Step 4 : `essai()` gagne ses témoins.** Ajouter aux `positifs` (raison attendue
  `"arete interdite"` pour tous) :
  `web/js -> web/html` via `web/html/parser.hpp` ; `web/js -> web/engine` via
  `web/engine/page.hpp` (raison `"en-tete hors table (R-C1)"`) ; `web/bind -> web/html` ;
  `web/bind -> web/engine` via `web/engine/html_page.hpp` (R-C1) ; `web/paint -> web/js` ;
  **`web/css -> web/js`** (module inexistant : c'est lui qui éprouve la moitié « par défaut ») ;
  `web/js -> daemon` ; `web/bind -> daemon` ; `render -> web/dom`.
  Aux `negatifs` : `web/js -> web/engine` via `web/engine/interrupt.hpp` ; `web/bind -> web/js` ;
  `web/bind -> web/dom` via `web/dom/host.hpp` ; `web/engine -> web/bind` ;
  `web/js -> common` via `common/overloaded.hpp` ; `main.cpp -> web/renderer`.

- [ ] **Step 5 : `essai_disque()` — l'épreuve qui passe par `scan()`.**

```python
def essai_disque():
    """L'ÉPREUVE QUI TRAVERSE scan(). essai() fabrique des tuples et appelle
    refus() directement : il est AVEUGLE aux deux trous qui vivent DANS scan()
    (le ".." avalé par le filtre de couche, et tests/ hors de portée). C'est la
    critique C1 de la revue du 6 septembre 2026 : le témoin ".." était vert
    AVANT et APRÈS le correctif qu'il devait prouver."""
    import tempfile
    racine = tempfile.mkdtemp(dir="/var/tmp", prefix="couches-essai-")
    try:
        os.makedirs(os.path.join(racine, "src/web/js"))
        os.makedirs(os.path.join(racine, "tests"))
        with open(os.path.join(racine, "src/web/js/faux.cpp"), "w") as f:
            f.write('#include "web/js/../dom/host.hpp"\n')
        with open(os.path.join(racine, "tests/test_web_js_faux.cpp"), "w") as f:
            f.write('#include "web/dom/document.hpp"\n')
        aretes, _n = scan(racine)
        v = refus(aretes)
        attendus = {"src/web/js/faux.cpp", "tests/test_web_js_faux.cpp"}
        trouves = {f for f, *_r in v}
        if trouves != attendus:
            print("ECHEC DE L'EPREUVE SUR DISQUE : attendu %s, obtenu %s"
                  % (sorted(attendus), sorted(trouves)))
            return 1
        print("ESSAI (sur disque, via scan) : les %d aretes ressortent" % len(attendus))
        return 0
    finally:
        import shutil
        shutil.rmtree(racine, ignore_errors=True)
```

  `essai()` appelle `essai_disque()` à la fin et rend son code s'il est non nul. ⚠️ Le chemin de
  fichier rendu par `scan()` pour un test doit être relatif à la **racine** (`tests/…`), pas à
  `src/` : l'écrire ainsi au Step 3.

- [ ] **Step 6 : ROUGE PUIS VERT — c'est le critère de la tâche.** Avant d'avoir appliqué les Steps
  2 et 3, `essai_disque()` doit **échouer**. Ordre imposé : écrire `essai_disque()` (Step 5)
  **d'abord**, lancer `python3 tools/couches.py --essai` → **rc=1**, et **copier la sortie au
  rapport**. Puis Steps 2 et 3 → rc=0. Puis `python3 tools/couches.py --strict` → **rc=0** sur
  l'arbre réel (si rouge : la liste blanche du hors-`web/` manque une arête réelle — la nommer,
  jamais élargir la règle sans raison écrite).

- [ ] **Step 7 : `tools/hermeticite.py`.** La preuve `-MM` du §4.7, **en outil** :

```python
#!/usr/bin/env python3
"""La preuve d'herméticité de web/js et web/bind, PAR LE COMPILATEUR (§4.7 de
la spec du J3). g++ -MM rend la clôture TRANSITIVE exacte, immune à
l'orthographe, aux gabarits et aux modules que le J4 ajoutera.

Elle était écrite en une ligne de shell, et cette ligne avait trois défauts
mesurés par la revue du 6 septembre 2026 : VERTE sans rien mesurer (aucune
garde de code de retour ni de non-vacuité), ROUGE sur du code juste (url.hpp
arrive par document.hpp), et AVEUGLE au ".." (grep -v 'src/web/js/' avalait
src/web/js/../dom/host.hpp). Cet outil ferme les trois.

Codes de sortie : 0 = hermétique ; 1 = une arête ; 2 = RIEN N'A ÉTÉ MESURÉ.
Un 2 n'est JAMAIS un succès."""
import argparse
import glob
import os
import re
import subprocess
import sys

# CE QUE LA CLÔTURE TRANSITIVE D'UN MODULE A LE DROIT DE CONTENIR SOUS src/web/.
# LISTE D'INCLUSION ANCRÉE, jamais une exclusion : une exclusion se relâche
# jusqu'à ce que la commande passe, une inclusion ne se relâche pas.
AUTORISE = {
    "web/js": [r"^src/web/js/", r"^src/web/engine/interrupt\.hpp$"],
    # url.hpp : il arrive par document.hpp, que host.hpp inclut ; web/url est
    # une feuille de type-valeur. web/bind N'A PAS le droit de l'inclure
    # DIRECTEMENT (couches.py) -- la division du travail, pas une contradiction.
    "web/bind": [r"^src/web/js/", r"^src/web/bind/", r"^src/web/dom/",
                 r"^src/web/url/url\.hpp$", r"^src/web/engine/interrupt\.hpp$"],
}


def deps(racine, cpp):
    r = subprocess.run(["g++", "-std=c++20", "-I", os.path.join(racine, "src"), "-MM", cpp],
                       capture_output=True, text=True)
    if r.returncode != 0:
        return None, r.stderr
    mots = r.stdout.replace("\\\n", " ").split()[1:]   # le premier est la cible "x.o:"
    out = []
    for m in mots:
        rel = os.path.relpath(os.path.normpath(os.path.join(racine, m) if not os.path.isabs(m) else m),
                              racine)
        out.append(rel.replace(os.sep, "/"))
    return out, ""


def verifier(racine, module):
    cpps = sorted(glob.glob(os.path.join(racine, "src", module, "*.cpp")))
    if not cpps:
        print("RIEN A MESURER : aucun .cpp sous src/%s" % module)
        return 2
    total, fautes = 0, []
    for cpp in cpps:
        d, err = deps(racine, cpp)
        if d is None:
            print("G++ A ECHOUE sur %s -- rien n'est mesure :\n%s" % (cpp, err))
            return 2
        total += len(d)
        for chemin in d:
            if not chemin.startswith("src/web/"):
                continue
            if not any(re.search(p, chemin) for p in AUTORISE[module]):
                fautes.append((os.path.relpath(cpp, racine), chemin))
    if total == 0:
        print("RIEN A MESURER : aucune dependance rendue pour %s" % module)
        return 2
    for cpp, chemin in fautes:
        print("INTERDIT : %s atteint %s (cloture transitive)" % (cpp, chemin))
    print("=== %s : %d dependance(s), %d interdite(s) ===" % (module, total, len(fautes)))
    return 1 if fautes else 0
```

  `essai()` : écrit dans `/var/tmp` un arbre-témoin — `src/web/dom/host.hpp` (vide),
  `src/web/js/a.cpp` = `#include "web/js/../dom/host.hpp"`, `src/web/js/b.cpp` =
  `#include "web/engine/interrupt.hpp"` + l'en-tête vide correspondant, et `src/web/bind/` **sans
  `.cpp`** — puis exige : `verifier(…, "web/js") == 1` **et** la ligne
  `src/web/dom/host.hpp` dans la sortie ; `verifier(…, "web/bind") == 2`. Sans argument, l'outil
  vérifie **les modules qui existent** et sort 2 si **aucun** n'existe.
  ⚠️ **Rouge puis vert, consigné** : écrire d'abord `essai()` avec `deps()` **sans**
  `os.path.normpath`, constater que le `..` passe (essai rc=1), puis normaliser.

- [ ] **Step 8 : épreuves et arbre réel.**

```
python3 tools/couches.py --essai        # rc=0
python3 tools/couches.py --strict       # rc=0
python3 tools/hermeticite.py --essai    # rc=0
python3 tools/hermeticite.py            # rc=2 AUJOURD'HUI : src/web/js n'existe pas -- et c'est juste
```

- [ ] **Step 9 : commit.**

```bash
git add tools/couches.py tools/hermeticite.py
git commit -m "feat(outils): les regles js et bind, le hors-web en regle, et une epreuve qui passe par scan

hermeticite.py remplace la ligne de shell du 4.7 : rc=2 sans mesure, chemins
normalises, liste d'inclusion ancree. Les deux epreuves ont ete rouges avant
leur correctif, sortie consignee au rapport.

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 2 : les valeurs, les chaînes, les objets, et le tas qui ALLOUE et DÉTRUIT

**Découpe, et pourquoi elle diffère d'un cheveu du §25.2** : la spec met « valeurs, chaînes,
objets » en tâche 2 et « le tas » en tâche 3 ; or une chaîne ne s'alloue **que** par le tas. La
frontière qu'un relecteur peut juger seule est ailleurs : **allouer et détruire** (ici) contre
**collecter** (tâche 3). Et chaque forme de cellule entre dans `CellKind` **avec son producteur** :
`Str`, `Env`, `Obj`, `Arr` ici ; `Chunk` à la tâche 6 ; `Fun` à la tâche 7 ; `Box` en phase B ;
`Regex` au satellite R4. Le `switch` exhaustif de destruction **force** chaque ajout à porter sa
branche.

**Files :**
- Create : `src/web/js/value.hpp`, `src/web/js/value.cpp`, `src/web/js/string.hpp`,
  `src/web/js/string.cpp`, `src/web/js/object.hpp`, `src/web/js/object.cpp`,
  `src/web/js/heap.hpp`, `src/web/js/heap.cpp`, `src/web/js/js.hpp`
- Test : `tests/test_web_js.cpp`

**Interfaces — produites, et consommées par TOUTES les tâches suivantes :**

```cpp
// src/web/js/value.hpp -- FEUILLE : n'inclut que <cstdint>.
#pragma once
#include <cstdint>

namespace sshos::web::js {

// UNE FORME PAR PRODUCTEUR. Chunk (tâche 6), Fun (tâche 7), Box (phase B) et
// Regex (satellite R4) entrent ICI avec la tâche qui les alloue : le switch
// exhaustif de Heap::detruire() refuse alors de compiler sans leur branche.
enum class CellKind : uint8_t { Str, Env, Obj, Arr };

class Heap;

// AUCUNE VIRTUELLE, et le destructeur est PROTÉGÉ ET NON VIRTUEL : `delete`
// sur un Cell* NE COMPILE PAS. Seul Heap détruit, et il détruit le TYPE EXACT
// par un switch sur cell_kind() (§6.2 de la spec).
class Cell {
 public:
  [[nodiscard]] CellKind cell_kind() const { return kind_; }
  Cell(const Cell&) = delete;
  Cell& operator=(const Cell&) = delete;

 protected:
  explicit Cell(CellKind k) : kind_(k) {}
  ~Cell() = default;

 private:
  friend class Heap;
  CellKind kind_;
  bool marked_ = false;
  uint32_t bytes_ = 0;       // ce que CETTE cellule impute au plafond
  Cell* next_ = nullptr;     // liste intrusive de TOUT l'alloué
};

class Str;
class Obj;

enum class Type : uint8_t { Undefined, Null, Bool, Number, String, Object, Function };

class Value {
 public:
  // ⚠️ LE MEMBRE ACTIF DE L'UNION EST INITIALISÉ (D.2 m29) : sans `c_(nullptr)`,
  // `constexpr Value v{};` est refusé (« incompletely initialized variable »).
  constexpr Value() : t_(Type::Undefined), c_(nullptr) {}
  static constexpr Value undefined() { return Value(); }
  static constexpr Value null() { Value v; v.t_ = Type::Null; return v; }
  static constexpr Value boolean(bool b) { Value v; v.t_ = Type::Bool; v.b_ = b; return v; }
  static constexpr Value number(double d) { Value v; v.t_ = Type::Number; v.d_ = d; return v; }
  static Value string(Str* s);     // JAMAIS nullptr (assert en Debug)
  static Value object(Obj* o);     // JAMAIS nullptr ; vaut pour PlainObj et Arr (un Env n'est
                                   // pas une valeur, un Fun passe par Value::function)

  [[nodiscard]] constexpr Type js_type() const { return t_; }
  [[nodiscard]] constexpr bool is_undefined() const { return t_ == Type::Undefined; }
  [[nodiscard]] constexpr bool is_null() const { return t_ == Type::Null; }
  [[nodiscard]] constexpr bool is_nullish() const { return t_ == Type::Undefined || t_ == Type::Null; }
  [[nodiscard]] constexpr bool is_bool() const { return t_ == Type::Bool; }
  [[nodiscard]] constexpr bool is_number() const { return t_ == Type::Number; }
  [[nodiscard]] constexpr bool is_string() const { return t_ == Type::String; }
  [[nodiscard]] constexpr bool is_object() const { return t_ == Type::Object || t_ == Type::Function; }

  // PRÉCONDITIONS, PAS DE VÉRIFICATION : l'appelant vient de lire js_type().
  [[nodiscard]] bool as_bool() const { return b_; }
  [[nodiscard]] double as_number() const { return d_; }
  [[nodiscard]] Str* as_str() const;
  [[nodiscard]] Obj* as_obj() const;            // valable pour Object ET Function
  // LE SEUL POINT QUE LE MARQUEUR LIT. nullptr sur une valeur immédiate.
  [[nodiscard]] Cell* as_cell() const {
    return (t_ == Type::String || t_ == Type::Object || t_ == Type::Function) ? c_ : nullptr;
  }

  bool operator==(const Value&) const = delete;   // === et == de JS ne sont pas ceux de C++

 private:
  friend class Obj;     // Value::function() vivra dans object.hpp (tâche 7), au plus près de Fun
  Type t_;
  union { Cell* c_; bool b_; double d_; };
};

[[nodiscard]] bool strict_equals(const Value& a, const Value& b);   // ===, ES5.1 §11.9.6
[[nodiscard]] bool same_value(const Value& a, const Value& b);      // SameValue, §9.12 (defineProperty)
[[nodiscard]] bool to_boolean(const Value& v);                      // ne peut pas lever
[[nodiscard]] int32_t to_int32(double d);                           // §9.5
[[nodiscard]] uint32_t to_uint32(double d);                         // §9.6
// ⚠️ IL N'EXISTE PAS DE to_number(const Value&) NI DE to_string(const Value&)
// LIBRES : ToPrimitive peut appeler du JavaScript. Ce sont des OPCODES (§9.4).

}  // namespace sshos::web::js
```

```cpp
// src/web/js/string.hpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>
#include "web/js/value.hpp"

namespace sshos::web::js {

// UNE CHAÎNE JS : des UNITÉS UTF-16, dans UN SEUL BLOC avec l'en-tête.
// `'é'.length === 1` et une paire de substitution vaut 2 : vrai PAR
// CONSTRUCTION. Les substituts ISOLÉS sont des valeurs légales ici ; c'est la
// frontière du pont (phase C) qui les remplace par U+FFFD.
class Str final : public Cell {
 public:
  [[nodiscard]] size_t length() const { return len_; }
  [[nodiscard]] const char16_t* units() const { return reinterpret_cast<const char16_t*>(this + 1); }
  [[nodiscard]] char16_t unit_at(size_t i) const { return units()[i]; }   // précondition i < length()
  [[nodiscard]] std::u16string_view view() const { return {units(), len_}; }
  [[nodiscard]] uint32_t hash() const { return hash_; }
  [[nodiscard]] bool interned() const { return interned_; }

  // ⚠️ NON MESURÉE (§16.1). Au-delà : RangeError à la concaténation.
  static constexpr size_t kMaxLength = 8u * 1024u * 1024u;

 private:
  friend class Heap;
  explicit Str(uint32_t len, uint32_t hash) : Cell(CellKind::Str), len_(len), hash_(hash) {}
  uint32_t len_;
  uint32_t hash_;
  bool interned_ = false;
};
static_assert(sizeof(Str) % alignof(char16_t) == 0);

// Égalité de CONTENU. Rapide si les deux sont internées (pointeurs).
[[nodiscard]] bool same_text(const Str* a, const Str* b);
[[nodiscard]] uint32_t hash_units(std::u16string_view s);   // FNV-1a sur les unités

}  // namespace sshos::web::js
```

```cpp
// src/web/js/object.hpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
#include "web/js/string.hpp"
#include "web/js/value.hpp"

namespace sshos::web::js {

// LES ATTRIBUTS D'UNE PROPRIÉTÉ (ES5.1 §8.6.1). `Accessor` : getter/setter au
// lieu de value. `Uninit` : liaison let/const dans sa zone morte temporelle.
enum PropFlag : uint8_t {
  kWritable = 1, kEnumerable = 2, kConfigurable = 4, kAccessor = 8, kUninit = 16,
};
inline constexpr uint8_t kDefaultData = kWritable | kEnumerable | kConfigurable;

struct Property {
  Str* key;          // JAMAIS nullptr ; interné SI la clé vient du bytecode (§7.1)
  Value value;       // données
  Value getter;      // accesseur (undefined si absent)
  Value setter;
  uint8_t flags;
};

class Obj : public Cell {
 public:
  [[nodiscard]] Obj* prototype() const { return proto_; }
  void set_prototype(Obj* p) { proto_ = p; }
  [[nodiscard]] bool extensible() const { return extensible_; }
  void prevent_extensions() { extensible_ = false; }

  // RECHERCHE DE PROPRIÉTÉ PROPRE. Par pointeur si les deux clés sont
  // internées, par contenu sinon -- les clés CALCULÉES ne sont jamais
  // internées (§7.1 : sinon `o[String(i)]` en boucle fait grossir la table
  // d'internement dans un tas plafonné).
  [[nodiscard]] Property* find_own(const Str* key);
  [[nodiscard]] const Property* find_own(const Str* key) const;
  // FAUX = plafond du tas, ou kMaxOwnProperties, ou objet non extensible.
  [[nodiscard]] bool add_own(Heap& h, Str* key, Value v, uint8_t flags);
  [[nodiscard]] bool add_accessor(Heap& h, Str* key, Value getter, Value setter, uint8_t flags);
  [[nodiscard]] bool remove_own(const Str* key);   // faux si absente ou non configurable
  [[nodiscard]] size_t own_count() const { return props_.size(); }
  [[nodiscard]] const Property& own_at(size_t i) const { return props_[i]; }   // ORDRE D'INSERTION

  static constexpr size_t kMaxOwnProperties = 1u << 20;
  // SEUIL DE L'INDEX (§21 de la spec) : au-delà, une table de hachage ouverte
  // double le vecteur. Sans lui, `for (i=0;i<1e5;i++) o['k'+i]=1` est
  // quadratique. L'anticiper coûte vingt lignes ; le découvrir coûte une tâche.
  static constexpr size_t kIndexThreshold = 8;

 protected:
  Obj(CellKind k, Obj* proto) : Cell(k), proto_(proto) {}
  ~Obj() = default;

 private:
  friend class Heap;
  void reindex();
  std::vector<Property> props_;
  std::vector<uint32_t> index_;   // vide sous le seuil ; sinon positions+1, 0 = libre
  Obj* proto_;
  bool extensible_ = true;
};

// L'OBJET ORDINAIRE. Une classe à part (et pas `Obj` lui-même) pour que
// CellKind::Obj ait un type exact à détruire.
class PlainObj final : public Obj {
 private:
  friend class Heap;
  explicit PlainObj(Obj* proto) : Obj(CellKind::Obj, proto) {}
};

// LE TABLEAU : une partie DENSE [0, dense.size()) toute présente, et la
// sémantique magique de `length`. Toute opération qui créerait un TROU dans
// la partie dense (écrire au-delà de dense.size(), delete au milieu)
// DÉSPÉCIALISE la queue concernée en propriétés ordinaires à clé décimale.
// `length` reste juste dans les deux régimes.
class Arr final : public Obj {
 public:
  [[nodiscard]] uint32_t length() const { return length_; }
  [[nodiscard]] std::vector<Value>& dense() { return dense_; }
  [[nodiscard]] const std::vector<Value>& dense() const { return dense_; }
  // Écrit l'indice i ; rend faux au plafond. Maintient length_.
  [[nodiscard]] bool put_index(Heap& h, uint32_t i, Value v);
  // `a.length = n` : tronque (partie dense ET propriétés indicées >= n).
  [[nodiscard]] bool set_length(Heap& h, uint32_t n);

 private:
  friend class Heap;
  explicit Arr(Obj* proto) : Obj(CellKind::Arr, proto) {}
  std::vector<Value> dense_;
  uint32_t length_ = 0;
};

// UN MAILLON DE PORTÉE (§5.4 de la spec, précision du 6 septembre) : PAS un
// Obj -- un maillon `with` EST l'objet de l'utilisateur, sur lequel on ne
// peut pas poser de drapeau de portée. Les LIAISONS vivent dans `objet`.
enum class EnvKind : uint8_t {
  Declarative,   // fonction, bloc let/const, catch, nom d'expression de fonction ;
                 // `objet` a un PROTOTYPE NUL, recherche par propriété PROPRE seule
  With,          // `objet` est l'objet de l'utilisateur ; [[HasProperty]] avec prototypes ;
                 // un appel résolu ici reçoit `this` = objet
  Global,        // l'objet global ; [[HasProperty]] avec prototypes
};

class Env final : public Cell {
 public:
  [[nodiscard]] EnvKind env_kind() const { return kind_; }
  [[nodiscard]] Obj* object() const { return objet_; }
  [[nodiscard]] Env* parent() const { return parent_; }

 private:
  friend class Heap;
  Env(EnvKind k, Obj* objet, Env* parent) : Cell(CellKind::Env), kind_(k), objet_(objet), parent_(parent) {}
  EnvKind kind_;
  Obj* objet_;
  Env* parent_;
};

}  // namespace sshos::web::js
```

```cpp
// src/web/js/heap.hpp -- tâche 2 : ALLOUER, COMPTER, DÉTRUIRE. La collecte
// (Tracer, RootSource, WeakHolder, collect_garbage, collect_when_idle, le
// mode torture) arrive à la tâche 3 et s'AJOUTE à cette classe.
#pragma once
#include <cstddef>
#include <string_view>
#include <vector>
#include "web/js/object.hpp"
#include "web/js/string.hpp"

namespace sshos::web::js {

class Heap {
 public:
  // ⚠️ NON MESURÉES (§16.1). kHardBytes est le PLAFOND ; au-delà, les
  // fabriques rendent nullptr et l'appelant DOIT le propager.
  static constexpr size_t kSoftBytes = 32u * 1024u * 1024u;
  static constexpr size_t kHardBytes = 64u * 1024u * 1024u;

  explicit Heap(size_t dur = kHardBytes);
  ~Heap();                       // détruit TOUT, type exact
  Heap(const Heap&) = delete;
  Heap& operator=(const Heap&) = delete;

  [[nodiscard]] Str* new_string(std::u16string_view s);   // CONTENU, jamais interné
  [[nodiscard]] Str* intern(std::u16string_view s);       // NOMS (littéraux du bytecode)
  [[nodiscard]] PlainObj* new_object(Obj* prototype);
  [[nodiscard]] Arr* new_array(Obj* prototype);
  // `objet` : pour Declarative, nullptr => le tas crée un PlainObj À PROTOTYPE NUL.
  [[nodiscard]] Env* new_env(EnvKind k, Obj* objet, Env* parent);

  // ⚠️ LA COMPTABILITÉ N'EST PAS SEULEMENT CELLE DES CELLULES : les vecteurs
  // derrière Obj (props_, index_) et Arr (dense_) vivent HORS des cellules et
  // échapperaient au plafond -- puis RLIMIT_AS tuerait LE MOTEUR. Tout ce qui
  // grossit charge ici, et décharge en rétrécissant ou à la destruction.
  [[nodiscard]] bool charge(size_t octets);
  void decharge(size_t octets);

  // VRAI dès que kSoftBytes est franchi. Lu par la boucle de la machine
  // (tâche 7), JAMAIS par une fabrique : une fabrique ne collecte jamais.
  [[nodiscard]] bool pressure() const { return live_ >= soft_; }

  [[nodiscard]] size_t live_bytes_for_tests() const { return live_; }
  [[nodiscard]] size_t cells_for_tests() const { return cells_; }
  // LE NOMBRE DE NOMS, PAS la taille de la table (qui compte aussi les cases
  // vides et les tombes).
  [[nodiscard]] size_t interned_for_tests() const { return interned_count_; }

 private:
  void* allouer(size_t octets);          // nullptr au plafond
  void enfiler(Cell* c, size_t octets);  // pose bytes_/next_, compte
  void detruire(Cell* c);                // switch EXHAUSTIF sur cell_kind()

  Cell* toutes_ = nullptr;
  size_t live_ = 0, soft_ = kSoftBytes, hard_;
  size_t cells_ = 0;
  // LA TABLE D'INTERNEMENT. Faible à partir de la tâche 3 (purgée au balayage).
  std::vector<Str*> interned_;          // hachage ouvert sur Str::hash()
  size_t interned_count_ = 0;
};

}  // namespace sshos::web::js
```

```cpp
// src/web/js/js.hpp -- LA FAÇADE. Le SEUL en-tête de web/js qu'un test inclut
// (règle de couches des tests, tâche 1). Chaque tâche y ajoute ses en-têtes.
#pragma once
#include "web/js/heap.hpp"
#include "web/js/object.hpp"
#include "web/js/string.hpp"
#include "web/js/value.hpp"
```

**Le code qui porte un piège, donné en entier :**

```cpp
// src/web/js/heap.cpp -- LA DESTRUCTION EXACTE.
void Heap::detruire(Cell* c) {
  const size_t octets = c->bytes_;
  // ⚠️ SWITCH EXHAUSTIF, -Wswitch -Werror : une forme de cellule neuve sans sa
  // branche NE COMPILE PAS. `delete static_cast<Obj*>(c)` sur un Arr serait de
  // l'UB (destructeur non virtuel) -- c'est pour ça qu'il n'y a pas de
  // `default:`.
  switch (c->cell_kind()) {
    case CellKind::Str:
      // Bloc unique : en-tête + unités. Destructeur trivial, puis le bloc.
      static_cast<Str*>(c)->~Str();
      ::operator delete(static_cast<void*>(c));
      break;
    case CellKind::Env: delete static_cast<Env*>(c); break;
    case CellKind::Obj: delete static_cast<PlainObj*>(c); break;
    case CellKind::Arr: delete static_cast<Arr*>(c); break;
  }
  live_ -= octets;
  --cells_;
}
```

⚠️ **Pour que `delete static_cast<Env*>(c)` compile alors que `~Cell()` est protégé**, les
destructeurs des classes concrètes sont **privés** et `Heap` est leur ami ; `Obj::~Obj()` est
protégé. L'implémenteur le vérifie : `delete static_cast<Cell*>(c)` doit **ne pas compiler**
(essai jetable dans `/var/tmp`, sortie au rapport).

⚠️ **La charge des vecteurs** : `add_own()` charge `sizeof(Property)` **avant** le `push_back`,
et si `capacity()` va changer, charge la **différence de capacité** (c'est ce qui est réellement
alloué). La décharge totale à la destruction est `capacity() * sizeof(élément)` pour chaque
vecteur. Un `Obj` qui grossit puis rétrécit ne rend **rien** tant qu'il vit : c'est juste, la
mémoire est toujours tenue.

**Algorithmes à écrire (corps laissé à l'implémenteur, règles qui mordent données) :**

- `new_string` : `allouer(sizeof(Str) + n * 2)`, placement-new de l'en-tête, copie des unités,
  `hash_units`. **`n > Str::kMaxLength` → nullptr** (l'appelant lève `RangeError`).
- `intern` : hachage ouvert sur `interned_` (taille puissance de deux, facteur de charge ≤ 0,5,
  rehachage en doublant **en chargeant la croissance**) ; si présent rend l'existant, sinon
  `new_string` + `interned_ = true`. Les tombes (entrées purgées à la tâche 3) valent un pointeur
  sentinelle, jamais `nullptr`, pour ne pas casser les chaînes de sondage.
- `find_own` sous le seuil : balayage linéaire, `same_text` ; au-delà : sondage dans `index_` sur
  `key->hash()`. `remove_own` efface de `props_` (ordre d'insertion conservé) puis `reindex()`.
- `Arr::put_index(i, v)` : `i < dense.size()` → écrire ; `i == dense.size()` et aucune propriété
  indicée ≥ i → `push_back` ; sinon → propriété ordinaire de clé décimale (`new_string`), et
  `length_ = max(length_, i + 1)`. ⚠️ Un indice est un entier **< 2³² − 1** (ES5.1 §15.4) :
  `a[4294967295]` est une propriété ordinaire qui **ne touche pas** `length`.

- [ ] **Step 1 : écrire les cas, en entier.** `tests/test_web_js.cpp` :

```cpp
// LE LANGAGE SEUL (§4.6, §18.5 de la spec du J3). Ce fichier n'inclut QUE
// harness.hpp, web/js/js.hpp et web/engine/interrupt.hpp -- la règle des tests
// de couches.py (tâche 1) le refuse sinon.
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include "harness.hpp"
#include "web/js/js.hpp"

using namespace sshos::web::js;

namespace {
// ⚠️ PAS de REQUIRE ici : sa forme est un `return;` nu, qui ne compile que dans
// une fonction void (tests/harness.hpp). Une exception est rattrapée par
// tests/main.cpp et devient un échec propre du cas.
Str* S(Heap& h, std::u16string_view s) {
  Str* r = h.new_string(s);
  if (r == nullptr) throw std::runtime_error("new_string a rendu nullptr");
  return r;
}
// ⚠️ UNE SEULE chaîne source : `std::u16string(std::to_string(i).begin(),
// std::to_string(i).end())` prendrait begin() et end() de DEUX temporaires
// différents -- comportement indéfini, que la première rédaction de ce plan
// contenait.
std::u16string u16(const std::string& s) { return std::u16string(s.begin(), s.end()); }
}  // namespace

TEST(web_js_a_string_counts_utf16_units_not_code_points) {
  Heap h;
  CHECK_EQ(S(h, u"é")->length(), size_t(1));
  CHECK_EQ(S(h, u"\U0001F600")->length(), size_t(2));   // une paire de substitution
  CHECK_EQ(S(h, u"\xD800")->length(), size_t(1));       // substitut ISOLÉ : légal ici
}

TEST(web_js_interning_shares_a_name_and_content_never_is) {
  Heap h;
  Str* a = h.intern(u"firstChild");
  Str* b = h.intern(u"firstChild");
  CHECK(a == b);
  CHECK(a->interned());
  Str* c = S(h, u"firstChild");
  Str* d = S(h, u"firstChild");
  CHECK(c != d);
  CHECK(!c->interned());
  CHECK(same_text(a, c));
}

TEST(web_js_strict_equality_follows_es51_not_cpp) {
  Heap h;
  const double nan = std::numeric_limits<double>::quiet_NaN();
  CHECK(!strict_equals(Value::number(nan), Value::number(nan)));
  CHECK(strict_equals(Value::number(0.0), Value::number(-0.0)));
  CHECK(!same_value(Value::number(0.0), Value::number(-0.0)));
  CHECK(same_value(Value::number(nan), Value::number(nan)));
  CHECK(strict_equals(Value::string(S(h, u"ab")), Value::string(S(h, u"ab"))));   // CONTENU
  PlainObj* o1 = h.new_object(nullptr);
  PlainObj* o2 = h.new_object(nullptr);
  CHECK(strict_equals(Value::object(o1), Value::object(o1)));
  CHECK(!strict_equals(Value::object(o1), Value::object(o2)));                    // IDENTITÉ
  CHECK(!strict_equals(Value::undefined(), Value::null()));
}

TEST(web_js_to_boolean_has_exactly_seven_false_values) {
  Heap h;
  CHECK(!to_boolean(Value::undefined()));
  CHECK(!to_boolean(Value::null()));
  CHECK(!to_boolean(Value::boolean(false)));
  CHECK(!to_boolean(Value::number(0.0)));
  CHECK(!to_boolean(Value::number(-0.0)));
  CHECK(!to_boolean(Value::number(std::nan(""))));
  CHECK(!to_boolean(Value::string(S(h, u""))));
  CHECK(to_boolean(Value::string(S(h, u"0"))));        // la chaîne "0" est VRAIE
  CHECK(to_boolean(Value::string(S(h, u"false"))));
  CHECK(to_boolean(Value::object(h.new_object(nullptr))));
}

TEST(web_js_to_int32_wraps_modulo_two_to_the_32) {
  CHECK_EQ(to_int32(4294967297.0), 1);
  CHECK_EQ(to_int32(2147483648.0), -2147483647 - 1);
  CHECK_EQ(to_int32(-1.0), -1);
  CHECK_EQ(to_int32(std::nan("")), 0);
  CHECK_EQ(to_int32(std::numeric_limits<double>::infinity()), 0);
  CHECK_EQ(to_int32(-2.7), -2);                  // troncature vers zéro
  CHECK_EQ(to_int32(1e20), 1661992960);          // 1e20 mod 2^32, signé
  CHECK_EQ(to_uint32(-1.0), 4294967295u);
}

TEST(web_js_a_default_value_is_a_constant_undefined) {
  constexpr Value v{};                           // D.2 m29 : doit COMPILER
  static_assert(v.js_type() == Type::Undefined);
  CHECK(v.as_cell() == nullptr);
}

TEST(web_js_own_properties_keep_insertion_order_across_delete) {
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  REQUIRE(o->add_own(h, h.intern(u"b"), Value::number(1), kDefaultData));
  REQUIRE(o->add_own(h, h.intern(u"a"), Value::number(2), kDefaultData));
  REQUIRE(o->add_own(h, h.intern(u"c"), Value::number(3), kDefaultData));
  REQUIRE(o->remove_own(h.intern(u"b")));
  REQUIRE(o->add_own(h, h.intern(u"b"), Value::number(4), kDefaultData));
  REQUIRE_EQ(o->own_count(), size_t(3));
  CHECK(same_text(o->own_at(0).key, h.intern(u"a")));
  CHECK(same_text(o->own_at(1).key, h.intern(u"c")));
  CHECK(same_text(o->own_at(2).key, h.intern(u"b")));   // ré-ajoutée : EN FIN
}

TEST(web_js_a_computed_key_finds_an_interned_one_by_content) {
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  REQUIRE(o->add_own(h, h.intern(u"k"), Value::number(7), kDefaultData));
  const Property* p = o->find_own(S(h, u"k"));          // clé CALCULÉE, non internée
  REQUIRE(p != nullptr);
  CHECK_EQ(p->value.as_number(), 7.0);
}

TEST(web_js_ten_thousand_properties_stay_findable_past_the_index_threshold) {
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  for (int i = 0; i < 10000; ++i) {
    const std::u16string k = u"k" + u16(std::to_string(i));
    REQUIRE(o->add_own(h, S(h, k), Value::number(i), kDefaultData));
  }
  for (int i = 0; i < 10000; i += 997) {
    const std::u16string k = u"k" + u16(std::to_string(i));
    const Property* p = o->find_own(S(h, k));
    REQUIRE(p != nullptr);
    CHECK_EQ(p->value.as_number(), double(i));
  }
  CHECK(o->remove_own(S(h, u"k5000")));
  CHECK(o->find_own(S(h, u"k5000")) == nullptr);
  CHECK(o->find_own(S(h, u"k5001")) != nullptr);   // le réindexage n'a rien perdu
}

TEST(web_js_a_non_configurable_property_cannot_be_removed) {
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  REQUIRE(o->add_own(h, h.intern(u"x"), Value::number(1), kWritable | kEnumerable));
  CHECK(!o->remove_own(h.intern(u"x")));
  CHECK(o->find_own(h.intern(u"x")) != nullptr);
}

TEST(web_js_an_array_write_past_the_end_moves_length_without_a_dense_hole) {
  Heap h;
  Arr* a = h.new_array(nullptr);
  REQUIRE(a->put_index(h, 0, Value::number(1)));
  REQUIRE(a->put_index(h, 1, Value::number(2)));
  CHECK_EQ(a->dense().size(), size_t(2));
  REQUIRE(a->put_index(h, 1000000, Value::number(3)));
  CHECK_EQ(a->length(), 1000001u);
  CHECK(a->dense().size() < 1000);             // AUCUN million de cases allouées
  REQUIRE(a->set_length(h, 1));
  CHECK_EQ(a->length(), 1u);
  CHECK_EQ(a->dense().size(), size_t(1));
  CHECK(a->find_own(S(h, u"1000000")) == nullptr);
}

TEST(web_js_the_index_two_to_the_32_minus_one_is_not_an_array_index) {
  Heap h;
  Arr* a = h.new_array(nullptr);
  REQUIRE(a->put_index(h, 4294967295u, Value::number(1)));   // propriété ORDINAIRE
  CHECK_EQ(a->length(), 0u);
}

TEST(web_js_a_declarative_scope_object_has_no_prototype) {
  Heap h;
  Env* e = h.new_env(EnvKind::Declarative, nullptr, nullptr);
  REQUIRE(e != nullptr);
  CHECK(e->object() != nullptr);
  CHECK(e->object()->prototype() == nullptr);   // §5.4 : sinon `toString` masque une variable externe
}

TEST(web_js_the_heap_refuses_past_its_hard_ceiling_and_says_so) {
  Heap h(64u * 1024u);                          // plafond de 64 Kio
  int n = 0;
  while (h.new_string(std::u16string(1000, u'x')) != nullptr) ++n;
  CHECK(n > 10);
  CHECK(n < 40);                                // ~2 Kio par chaîne : borné
  CHECK(h.live_bytes_for_tests() <= 64u * 1024u);
}

TEST(web_js_the_heap_charges_the_vectors_behind_an_object) {
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  const size_t avant = h.live_bytes_for_tests();
  for (int i = 0; i < 100; ++i) {
    REQUIRE(o->add_own(h, S(h, u"p" + std::u16string(1, char16_t(u'A' + i % 26)) + char16_t(u'a' + i / 26)),
                       Value::number(i), kDefaultData));
  }
  // 100 propriétés DE 40 octets AU MOINS, plus leurs 100 clés : le vecteur
  // compte. Sans la charge du vecteur, ce delta ne verrait que les chaînes.
  CHECK(h.live_bytes_for_tests() - avant >= 100 * sizeof(Property));
}

TEST(web_js_destroying_a_heap_destroys_every_cell_kind_exactly) {
  // SOUS ASan, c'est le cas qui prouve la destruction exacte : un
  // `delete static_cast<Obj*>` sur un Arr fuirait le vecteur dense ou
  // corromprait le tas. Sans assertion : le rapport ASan EST l'assertion.
  Heap h;
  for (int i = 0; i < 1000; ++i) {
    (void)h.new_string(u"abc");
    PlainObj* o = h.new_object(nullptr);
    (void)o->add_own(h, h.intern(u"x"), Value::number(i), kDefaultData);
    Arr* a = h.new_array(nullptr);
    (void)a->put_index(h, 0, Value::object(o));
    (void)h.new_env(EnvKind::Declarative, nullptr, nullptr);
  }
  CHECK_EQ(h.cells_for_tests(), size_t(4000 + 1000 /* objets des Env */ + 1 /* "x" interné */));
}
```

- [ ] **Step 2 : lancer, constater l'échec de compilation** (les en-têtes n'existent pas).
- [ ] **Step 3 : écrire `value.hpp`/`.cpp`, `string.hpp`/`.cpp`, `object.hpp`/`.cpp`,
  `heap.hpp`/`.cpp`, `js.hpp`** selon les interfaces et les règles ci-dessus.
- [ ] **Step 4 : lancer `web_js_*` en Release puis en Debug (ASan/UBSan)** ; tout passe, **aucun
  rapport sanitizer**. Si le compte de `web_js_destroying_a_heap_destroys_every_cell_kind_exactly`
  diffère, **c'est le compte de l'implémentation qui doit être expliqué au rapport**, pas le cas
  qui doit être retouché pour passer.
- [ ] **Step 5 : discrimination.** (a) Retirer la ligne `kIndexThreshold`/l'index (tout en
  linéaire) : le cas des dix mille propriétés **passe encore** (c'est une garde de performance) —
  le **déclarer** au rapport et mesurer son temps avant/après ; (b) retirer `c_(nullptr)` du
  constructeur : `web_js_a_default_value_is_a_constant_undefined` **ne compile plus** ;
  (c) faire hériter `Env` d'un prototype `Object` : le cas du prototype nul rougit. Restaurer par
  `git checkout -- FICHIER && touch FICHIER`.
- [ ] **Step 6 : vérifications mécaniques.**

```
python3 tools/hermeticite.py --module web/js      # rc=0 : la première mesure RÉELLE
python3 tools/couches.py --strict                 # rc=0
for n in cell_kind js_type as_cell units unit_at same_text same_value hash_units \
         find_own add_own add_accessor remove_own own_at put_index set_length \
         env_kind new_env new_string intern charge decharge pressure; do
  printf '%s ' $n; grep -rnw "$n" src/ | grep -v '^src/web/js/' | wc -l; done
nm build-release/CMakeFiles/sshos_core.dir/src/web/js/*.o | grep _GLOBAL__sub_I_   # -> VIDE
```

  ⚠️ **Collision attendue et à trancher ici** : `intern`, `charge` et `pressure` sont des mots
  courants. Si l'un sort non nul, le **renommer** (`intern_name`, `charge_bytes`,
  `under_pressure`) **dans ce plan et dans la spec**, et le dire au rapport — jamais le laisser
  sous la règle qu'il viole.

- [ ] **Step 7 : commit.**

```bash
git add src/web/js tests/test_web_js.cpp
git commit -m "feat(js): les valeurs, les chaines UTF-16, les objets, et le tas qui alloue et detruit

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 3 : le tas qui COLLECTE — marquage à pile explicite, tables faibles, mode torture

**Files :**
- Modify : `src/web/js/heap.hpp`, `src/web/js/heap.cpp`
- Test : `tests/test_web_js_gc.cpp` ; banc : `tests/test_web_js_bench.cpp`

**Interfaces — ajoutées à `heap.hpp` :**

```cpp
class Tracer {
 public:
  void trace(Cell* c);            // no-op sur nullptr ; empile si non marquée
  void trace(const Value& v) { trace(v.as_cell()); }
 private:
  friend class Heap;
  // ⚠️ PILE EXPLICITE, JAMAIS LA RÉCURSION. Deux SIGSEGV par récursion au J2 ;
  // un graphe JS profond de 100 000 se fabrique en une ligne.
  std::vector<Cell*> gris_;
};

// LES RACINES QUI VIENNENT D'AILLEURS QUE DU TAS. Phase 1.
class RootSource {
 public:
  virtual ~RootSource() = default;
  virtual void trace_roots(Tracer& t) = 0;
};

// LES TABLES FAIBLES. Phase 2 : APRÈS le marquage, AVANT le balayage -- l'ordre
// n'est pas commutatif (avant : elle libérerait des vivants ; après : elle
// lirait des cellules déjà libérées).
class WeakHolder {
 public:
  virtual ~WeakHolder() = default;
  virtual void drop_unmarked() = 0;
};

[[nodiscard]] bool is_marked(const Cell* c);

// Dans class Heap, PUBLIC :
  void add_root_source(RootSource* s);
  void remove_root_source(RootSource* s);   // ⚠️ un pont détruit qui oublie ceci
  void add_weak_holder(WeakHolder* w);      //    est tracé à la collecte suivante
  void remove_weak_holder(WeakHolder* w);

  // LE SECOND POINT DE COLLECTE, HORS EXÉCUTION (§10.4 bis de la spec). Il
  // REFUSE -- rend faux, ne collecte pas -- si une exécution est en cours sur
  // ce tas : la propriété « jamais de collecte pendant qu'un natif tient un
  // Cell* nu » est alors VÉRIFIÉE À L'EXÉCUTION, pas seulement par discipline.
  [[nodiscard]] bool collect_when_idle();

  // LE MARQUEUR D'EXÉCUTION. La Vm (tâche 7) en tient un pendant dispatch().
  class Execution {
   public:
    explicit Execution(Heap& h) : h_(h) { ++h_.en_execution_; }
    ~Execution() { --h_.en_execution_; }
    Execution(const Execution&) = delete;
    Execution& operator=(const Execution&) = delete;
   private:
    Heap& h_;
  };

  // ⚠️ FRÈRE EXACT DE InputStream::set_compact_at_for_tests() : sans elle,
  // aucune fixture n'atteint le plafond et la branche « tas plein » n'a AUCUN
  // cas discriminant. C'est la spec qui l'exige (§10).
  void set_limits_for_tests(size_t doux, size_t dur);
  [[nodiscard]] size_t collections_for_tests() const { return collections_; }
  // ⚠️ MODE TORTURE (§10.3) -- NON FACULTATIF : pressure() rend VRAI À CHAQUE
  // appel, donc la machine collecte à CHAQUE frontière d'instruction. Toute la
  // campagne web_js_* est rejouée avec, sous ASan. S'il n'est pas livré par la
  // tâche qui livre le tas, il ne le sera jamais.
  void set_gc_stress_for_tests(bool on) { stress_ = on; }

// ET pressure() DEVIENT :
  [[nodiscard]] bool pressure() const { return stress_ || live_ >= soft_; }

// PRIVÉ :
  friend class Vm;          // déclarée à la tâche 7 ; seule appelante de
  void collect_garbage();   // collect_garbage() DANS l'exécution
  void tracer_enfants(Tracer& t, Cell* c);   // switch EXHAUSTIF, jumeau de detruire()
  std::vector<RootSource*> racines_;
  std::vector<WeakHolder*> faibles_;
  uint32_t en_execution_ = 0;
  size_t collections_ = 0;
  bool stress_ = false;
```

⚠️ **`friend class Vm;` nomme un type de `web/js` — légal.** C'est un `friend class
bind::WindowHeap` qui serait interdit : il ferait nommer à `web/js` un type de `web/bind`. Ne pas
l'introduire, même « provisoirement ».

**Le code qui porte un piège, en entier :**

```cpp
void Heap::collect_garbage() {
  ++collections_;
  Tracer t;
  // PHASE 1 -- les sources, dans l'ordre d'enregistrement, puis la fermeture.
  for (RootSource* s : racines_) s->trace_roots(t);
  while (!t.gris_.empty()) {
    Cell* c = t.gris_.back();
    t.gris_.pop_back();
    tracer_enfants(t, c);       // ⚠️ EMPILE, NE RÉCURSE PAS
  }
  // PHASE 2 -- les tables faibles. La table d'internement EST une table faible :
  // un nom que plus rien ne tient part, et sa case devient une TOMBE (jamais
  // nullptr : ce serait casser les chaînes de sondage du hachage ouvert).
  purger_interned();
  for (WeakHolder* w : faibles_) w->drop_unmarked();
  // PHASE 3 -- le balayage : détruire le non-marqué, démarquer le reste.
  Cell** lien = &toutes_;
  while (Cell* c = *lien) {
    if (!c->marked_) { *lien = c->next_; detruire(c); }
    else { c->marked_ = false; lien = &c->next_; }
  }
}

void Tracer::trace(Cell* c) {
  if (c == nullptr || c->marked_) return;
  c->marked_ = true;            // MARQUER À L'EMPILAGE : une cellule n'entre qu'une fois
  gris_.push_back(c);
}

bool Heap::collect_when_idle() {
  if (en_execution_ != 0) return false;
  collect_garbage();
  return true;
}
```

⚠️ **`gris_` grossit sans passer par `charge()`** : c'est un vecteur **temporaire** de la collecte,
borné par le nombre de cellules vivantes (8 octets chacune) — sous le plafond de 64 Mio, au pire
quelques Mio. Le déclarer en commentaire sur place ; ne **pas** le charger (une collecte qui
échouerait faute de plafond serait pire).

- [ ] **Step 1 : les cas.** `tests/test_web_js_gc.cpp` :

```cpp
#include <string>
#include <vector>
#include "harness.hpp"
#include "web/js/js.hpp"

using namespace sshos::web::js;

namespace {
// UNE RACINE DE TEST : tient une liste de cellules, comme le fera la Vm.
struct Racines final : RootSource {
  std::vector<Cell*> tenues;
  void trace_roots(Tracer& t) override { for (Cell* c : tenues) t.trace(c); }
};
}  // namespace

TEST(web_js_gc_an_unreachable_object_is_collected) {
  Heap h;
  Racines r;
  h.add_root_source(&r);
  (void)h.new_object(nullptr);
  const size_t avant = h.cells_for_tests();
  REQUIRE(h.collect_when_idle());
  CHECK(h.cells_for_tests() < avant);
  h.remove_root_source(&r);
}

TEST(web_js_gc_a_rooted_object_and_everything_it_reaches_survive) {
  Heap h;
  Racines r;
  h.add_root_source(&r);
  PlainObj* o = h.new_object(nullptr);
  Str* s = h.new_string(u"valeur");
  REQUIRE(o->add_own(h, h.intern(u"k"), Value::string(s), kDefaultData));
  r.tenues.push_back(o);
  REQUIRE(h.collect_when_idle());
  REQUIRE(h.collect_when_idle());              // DEUX fois : le démarquage doit avoir eu lieu
  const Property* p = o->find_own(h.intern(u"k"));
  REQUIRE(p != nullptr);
  CHECK(same_text(p->value.as_str(), s));      // sous ASan : un UAF ici si s a été balayée
  h.remove_root_source(&r);
}

TEST(web_js_gc_marks_a_hundred_thousand_deep_chain_without_recursing) {
  // var o={}; var p=o; for(var i=0;i<1e5;i++){p.n={}; p=p.n;}
  Heap h;
  Racines r;
  h.add_root_source(&r);
  PlainObj* tete = h.new_object(nullptr);
  r.tenues.push_back(tete);
  PlainObj* p = tete;
  Str* n = h.intern(u"n");
  for (int i = 0; i < 100000; ++i) {
    PlainObj* q = h.new_object(nullptr);
    REQUIRE(q != nullptr);
    REQUIRE(p->add_own(h, n, Value::object(q), kDefaultData));
    p = q;
  }
  const size_t avant = h.cells_for_tests();
  REQUIRE(h.collect_when_idle());              // un marqueur récursif meurt ICI sous -O0
  CHECK_EQ(h.cells_for_tests(), avant);
  h.remove_root_source(&r);
}

TEST(web_js_gc_an_unreferenced_name_leaves_the_intern_table) {
  Heap h;
  (void)h.intern(u"ephemere");
  REQUIRE_EQ(h.interned_for_tests(), size_t(1));
  REQUIRE(h.collect_when_idle());
  CHECK_EQ(h.interned_for_tests(), size_t(0));
  Str* a = h.intern(u"ephemere");              // réinterné : la tombe n'a rien cassé
  CHECK(a != nullptr);
  CHECK(a == h.intern(u"ephemere"));
}

namespace {
// UNE TABLE FAIBLE DE TEST, qui vérifie l'ORDRE : au moment où elle est
// appelée, le marquage est fini (les tenues sont marquées) et le balayage n'a
// pas commencé (les autres sont encore allouées, lisibles sous ASan).
struct Faible final : WeakHolder {
  std::vector<Cell*> entrees;
  size_t marquees_vues = 0;
  void drop_unmarked() override {
    std::vector<Cell*> gardees;
    for (Cell* c : entrees) {
      if (is_marked(c)) { gardees.push_back(c); ++marquees_vues; }
      else { (void)c->cell_kind(); }           // LIRE une cellule condamnée : ASan crie si déjà libérée
    }
    entrees = gardees;
  }
};
}  // namespace

TEST(web_js_gc_a_weak_table_runs_after_marking_and_before_sweeping) {
  Heap h;
  Racines r;
  Faible f;
  h.add_root_source(&r);
  h.add_weak_holder(&f);
  PlainObj* tenu = h.new_object(nullptr);
  PlainObj* lache = h.new_object(nullptr);
  r.tenues.push_back(tenu);
  f.entrees = {tenu, lache};
  REQUIRE(h.collect_when_idle());
  CHECK_EQ(f.marquees_vues, size_t(1));
  REQUIRE_EQ(f.entrees.size(), size_t(1));
  CHECK(f.entrees[0] == tenu);
  h.remove_weak_holder(&f);
  h.remove_root_source(&r);
}

TEST(web_js_gc_collect_when_idle_refuses_during_an_execution) {
  Heap h;
  {
    Heap::Execution ex(h);
    CHECK(!h.collect_when_idle());
    CHECK_EQ(h.collections_for_tests(), size_t(0));
  }
  CHECK(h.collect_when_idle());
}

TEST(web_js_gc_the_stress_mode_makes_every_check_a_pressure) {
  Heap h;
  CHECK(!h.pressure());
  h.set_gc_stress_for_tests(true);
  CHECK(h.pressure());
}

TEST(web_js_gc_test_limits_reach_the_ceiling_with_a_small_fixture) {
  Heap h;
  h.set_limits_for_tests(4096, 8192);
  int n = 0;
  while (h.new_object(nullptr) != nullptr) ++n;
  CHECK(n > 0);
  CHECK(h.pressure());
}
```

  Et dans `tests/test_web_js_bench.cpp` (un **banc** : il imprime, il n'échoue pas sur un seuil —
  le J2 a tranché ça) :

```cpp
#include <chrono>
#include <cstdio>
#include "harness.hpp"
#include "web/js/js.hpp"

using namespace sshos::web::js;

// MESURE N° 3 DU §16.3 : LA PAUSE DE collect_garbage() -- la seule section
// ininterruptible de web/js -- contre le budget de 100 ms du §14.3 du maître.
// Protocole du §16.2 : dix passes, min ET max SÉPARÉS.
TEST(web_js_bench_gc_pause_on_a_full_live_heap) {
  struct R final : RootSource {
    PlainObj* tete = nullptr;
    void trace_roots(Tracer& t) override { t.trace(tete); }
  } r;
  double mn = 1e18, mx = 0;
  size_t cellules = 0;
  for (int passe = 0; passe < 10; ++passe) {
    Heap h;
    h.add_root_source(&r);
    r.tete = h.new_object(nullptr);
    PlainObj* p = r.tete;
    Str* n = h.intern(u"n");
    while (h.live_bytes_for_tests() < Heap::kSoftBytes) {   // un tas PLEIN de vivants
      PlainObj* q = h.new_object(nullptr);
      if (q == nullptr || !p->add_own(h, n, Value::object(q), kDefaultData)) break;
      p = q;
    }
    cellules = h.cells_for_tests();
    const auto a = std::chrono::steady_clock::now();
    (void)h.collect_when_idle();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    if (ms < mn) mn = ms;
    if (ms > mx) mx = ms;
    h.remove_root_source(&r);
  }
  std::printf("  BANC gc : %zu cellules vivantes, pause min %.1f ms max %.1f ms (budget 100 ms)\n",
              cellules, mn, mx);
}
```

- [ ] **Step 2 : constater le rouge** (compilation : rien n'existe).
- [ ] **Step 3 : implémenter** selon les interfaces et le code ci-dessus.
- [ ] **Step 4 : Release puis Debug.** Les huit cas passent ; **aucun rapport ASan**.
- [ ] **Step 5 : discrimination.** (a) Remplacer la boucle sur `gris_` par une récursion :
  `web_js_gc_marks_a_hundred_thousand_deep_chain_without_recursing` doit **tuer le processus
  ouvrier** en Debug (le superviseur le rapporte) — sinon le cas ne prouve rien, **le dire** ;
  (b) appeler `drop_unmarked()` **après** le balayage : le cas de l'ordre fait crier ASan ;
  (c) retirer la garde `en_execution_` : le cas du refus rougit ; (d) balayer sans démarquer : le
  second `collect_when_idle()` du cas « rooted » détruit l'objet tenu — UAF sous ASan.
- [ ] **Step 6 : la mesure n° 3.** `build-release/termos_tests web_js_bench_gc_pause_on_a_full_live_heap`,
  avec `/proc/loadavg` avant et après. **Copier la ligne `BANC gc` au rapport** et dans le §16.4 de
  la spec (ligne « pause du ramasse-miettes »). Si le **maximum** dépasse 100 ms, ce n'est pas un
  échec de tâche : c'est un **fait** qui ouvre la question du GC incrémental mono-fil (§21), à
  écrire tel quel.
- [ ] **Step 7 : commit.**

```bash
git add src/web/js/heap.hpp src/web/js/heap.cpp tests/test_web_js_gc.cpp tests/test_web_js_bench.cpp \
        docs/superpowers/specs/2026-09-05-jalon-3-javascript-design.md
git commit -m "feat(js): le marquage-balayage a pile explicite, les tables faibles, et le mode torture

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 4 : le lexeur — jetons, fins de ligne pour l'ASI, et une consultation par jeton

**Files :**
- Create : `src/web/js/lexer.hpp`, `src/web/js/lexer.cpp`
- Test : `tests/test_web_js_lexer.cpp`

**Trois décisions prises ici, pour ne pas les laisser à l'implémenteur :**

1. **Les littéraux `/…/` sont reconnus dès la phase A.** Sans ça, `a / b / c` et `x = /b/g` sont
   indistinguables et le reste du script se lit de travers. Le **but lexical** (division ou
   expression régulière) est fourni **par l'analyseur** à chaque appel — c'est la seule façon
   correcte en ES5.1. Le compilateur (tâche 6) **refuse nommément** un littéral `/…/` jusqu'au
   satellite R4 : « les expressions régulières arrivent avec le satellite RegExp » — un refus
   temporaire, **déclaré au rapport et retiré par R4**.
2. **Identifiants non ASCII acceptés largement** : toute unité ≥ U+0080 qui n'est ni un blanc ni
   une fin de ligne est une partie d'identifiant. Plus permissif que la norme (qui exige les
   catégories Unicode), **jamais plus strict** : aucun programme valide n'est rejeté, et aucun
   programme valide ne change de sens. Écrit en commentaire sur place.
3. **`<!--` et `-->` en tête de ligne valent un commentaire d'une ligne.** Ce n'est pas ES5.1 (ce
   sera l'Annexe B d'ES2015) mais c'est le web réel : `<script><!-- … //--></script>` existe sur
   des pages anciennes, et le refuser ferait échouer le script entier.

Et les deux extensions d'ES5.1 Annexe B que les navigateurs tiennent : littéraux **octaux
hérités** (`010` vaut 8, `08` vaut 8 en décimal, B.1.1) et **échappements octaux** dans les
chaînes (`"\101"` vaut `"A"`, B.1.2). Lire `010` comme 10 serait un résultat plausible et faux.

**Interfaces :**

```cpp
// src/web/js/lexer.hpp
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "web/engine/interrupt.hpp"

namespace sshos::web::js {

enum class Tok : uint8_t {
  Eof, Error, Interrupted,
  Ident,        // y compris `let`, `of`, `get`, `set` : contextuels, l'analyseur tranche
  Keyword,
  Number, String,
  Regex,        // texte_ = corps, drapeaux_ = drapeaux
  // GABARITS : `a${ -> TemplateHead ; }b${ -> TemplateMiddle ; }c` -> TemplateTail ;
  // `abc` sans substitution -> NoSubstTemplate. La valeur cuite est dans texte_.
  NoSubstTemplate, TemplateHead, TemplateMiddle, TemplateTail,
  Punct,
};

enum class Kw : uint8_t {
  Break, Case, Catch, Continue, Debugger, Default, Delete, Do, Else, Finally, For,
  Function, If, In, Instanceof, New, Return, Switch, This, Throw, Try, Typeof, Var,
  Void, While, With, Null, True, False, Const,
  // RÉSERVÉS POUR L'AVENIR (ES5.1 §7.6.1.2) : l'analyseur les REFUSE NOMMÉMENT
  // (§5.2 de la spec : « `class` n'existe pas au jalon 3 »).
  Class, Enum, Extends, Super, Export, Import,
};

enum class Punct : uint8_t {
  LBrace, RBrace, LParen, RParen, LBracket, RBracket, Dot, Semi, Comma,
  Lt, Gt, Le, Ge, Eq, Ne, StrictEq, StrictNe, Plus, Minus, Star, Percent,
  PlusPlus, MinusMinus, Shl, Shr, Ushr, Amp, Pipe, Caret, Bang, Tilde,
  AmpAmp, PipePipe, Question, Colon, Assign, PlusAssign, MinusAssign,
  StarAssign, PercentAssign, ShlAssign, ShrAssign, UshrAssign, AmpAssign,
  PipeAssign, CaretAssign, Slash, SlashAssign, Arrow,
  Ellipsis,     // reconnu pour être REFUSÉ NOMMÉMENT (§5.2), jamais lu comme trois points
};

struct Token {
  Tok tok = Tok::Eof;
  Kw kw = Kw::Break;            // si tok == Keyword
  Punct punct = Punct::Semi;    // si tok == Punct
  double number = 0;            // si tok == Number
  std::u16string text;          // Ident (après \uXXXX), String/Template (cuite), Regex (corps), Error (message)
  std::u16string flags;         // si tok == Regex
  uint32_t start = 0, end = 0;  // décalages en UNITÉS dans la source
  uint32_t line = 1, col = 1;   // du premier caractère, pour les messages
  // ⚠️ L'ASI REPOSE ENTIÈREMENT SUR CE BIT : vrai si au moins une fin de
  // ligne (LF, CR, U+2028, U+2029, ou un commentaire /* */ qui en contient
  // une) sépare ce jeton du précédent.
  bool newline_before = false;
};

enum class Goal : uint8_t { Division, RegExp };

class Lexer {
 public:
  explicit Lexer(std::u16string_view source);
  // UN JETON. ⚠️ CONSULTE `in` À CHAQUE APPEL (§15.1, boucle n° 2) : un script
  // minifié de 1 Mio est un seul appel de compile(), et sans ce poll le moteur
  // cesse de répondre pendant toute la compilation. Rend Tok::Interrupted dès
  // que in.stopped().
  [[nodiscard]] Token jeton_suivant(Goal goal, Interrupt& in);
  // APRÈS le `}` qui ferme une substitution de gabarit : relit la suite comme
  // TemplateMiddle ou TemplateTail. Appelé par l'analyseur, qui seul sait
  // qu'un `}` ferme une substitution plutôt qu'un bloc.
  [[nodiscard]] Token suite_de_gabarit(Interrupt& in);
  [[nodiscard]] uint32_t position() const { return pos_; }
  // L'analyseur rembobine pour les deux seules lectures à deux jetons
  // d'ES5.1+ : `(`…`)` `=>` (fonction fléchée) et `let` en tête d'instruction.
  void rembobiner(uint32_t pos, uint32_t line, uint32_t col);

 private:
  std::u16string_view src_;
  uint32_t pos_ = 0, line_ = 1, col_ = 1;
  bool debut_de_ligne_ = true;   // pour `-->` (commentaire HTML de fin)
};

[[nodiscard]] bool is_line_terminator(char16_t c);   // LF CR U+2028 U+2029
[[nodiscard]] bool is_js_whitespace(char16_t c);     // TAB VT FF SP NBSP FEFF + Zs (liste close)

}  // namespace sshos::web::js
```

**Règles qui mordent, pour l'implémenteur :**

- **Nombres** : `0x1F` ; `.5`, `5.`, `5e-3`, `1E+21` ; octal hérité `0[0-7]+` (et `08`/`09`
  décimaux). La conversion décimale passe par **`strtod` sur une copie ASCII** — correctement
  arrondie par la glibc ; ne **jamais** accumuler `v = v*10 + d` en double, qui perd la dernière
  décimale au-delà de 2⁵³. Un identifiant collé à un nombre (`3in`) est une **erreur**.
- **Chaînes** : `\n \t \r \b \f \v \0` (si non suivi d'un chiffre), `\xHH`, `\uHHHH`, octaux
  hérités `\0`–`\377`, continuation de ligne `\` + fin de ligne (rien n'est ajouté), et tout autre
  `\c` vaut `c`. **Une fin de ligne non échappée dans une chaîne est une erreur** (« chaîne non
  terminée », avec ligne et colonne).
- **Commentaires** : `//`, `/* */` (un `/* */` qui contient une fin de ligne **pose
  `newline_before`**), `<!--` n'importe où, `-->` en début de ligne seulement.
- **But `RegExp`** : `/` ouvre un littéral ; il se termine au `/` qui n'est ni échappé ni dans une
  classe `[…]` ; une fin de ligne avant est une erreur ; les drapeaux sont les parties
  d'identifiant qui suivent. **Le lexeur ne valide pas le motif** : c'est le satellite.
- **Gabarits** : `` ` `` ouvre ; `${` clôt un `TemplateHead` ; la valeur **cuite** applique les
  mêmes échappements que les chaînes ; une fin de ligne **est permise** dans un gabarit (et
  normalisée en `\n` si c'est `\r\n`).

- [ ] **Step 1 : les cas.** `tests/test_web_js_lexer.cpp` :

```cpp
#include <string>
#include <vector>
#include "harness.hpp"
#include "web/engine/interrupt.hpp"
#include "web/js/js.hpp"

using namespace sshos::web;
using namespace sshos::web::js;

namespace {
// Tous les jetons d'une source, au but Division sauf quand le précédent
// permet une expression (heuristique de TEST uniquement : l'analyseur réel
// fournit le but). Suffit pour ces cas, qui ne mêlent pas les deux.
std::vector<Token> tous(std::u16string_view src, Goal goal = Goal::Division) {
  Lexer lx(src);
  Interrupt in;
  std::vector<Token> out;
  for (;;) {
    Token t = lx.jeton_suivant(goal, in);
    out.push_back(t);
    if (t.tok == Tok::Eof || t.tok == Tok::Error || t.tok == Tok::Interrupted) break;
  }
  return out;
}
}  // namespace

TEST(web_js_lexer_reads_numbers_in_every_es51_form) {
  const auto t = tous(u"0x1F .5 5. 5e-3 1E+21 010 08 9007199254740993");
  REQUIRE(t.size() >= 9);
  CHECK_EQ(t[0].number, 31.0);
  CHECK_EQ(t[1].number, 0.5);
  CHECK_EQ(t[2].number, 5.0);
  CHECK_EQ(t[3].number, 0.005);
  CHECK_EQ(t[4].number, 1e21);
  CHECK_EQ(t[5].number, 8.0);                    // octal hérité, Annexe B
  CHECK_EQ(t[6].number, 8.0);                    // 08 : décimal
  CHECK_EQ(t[7].number, 9007199254740992.0);     // arrondi CORRECT, pas une accumulation
}

TEST(web_js_lexer_refuses_an_identifier_glued_to_a_number) {
  const auto t = tous(u"3in x");
  CHECK(t.front().tok == Tok::Error);
}

TEST(web_js_lexer_cooks_every_string_escape) {
  const auto t = tous(u"'a\\nb' '\\x41\\u0042' '\\101' 'x\\\ny' '\\q' \"\\0\"");
  REQUIRE(t.size() >= 6);
  CHECK(t[0].text == u"a\nb");
  CHECK(t[1].text == u"AB");
  CHECK(t[2].text == u"A");          // octal hérité
  CHECK(t[3].text == u"xy");         // continuation de ligne : rien n'est ajouté
  CHECK(t[4].text == u"q");
  CHECK(t[5].text == std::u16string(1, u'\0'));
}

TEST(web_js_lexer_reports_an_unterminated_string_with_its_position) {
  const auto t = tous(u"x;\n  'abc\nd'");
  const Token& e = t.back();
  REQUIRE(e.tok == Tok::Error);
  CHECK_EQ(e.line, 2u);
  CHECK_EQ(e.col, 3u);
}

TEST(web_js_lexer_flags_a_newline_for_automatic_semicolon_insertion) {
  const auto t = tous(u"a\nb /*\n*/ c /* */ d\u2028e");
  REQUIRE(t.size() >= 5);
  CHECK(!t[0].newline_before);
  CHECK(t[1].newline_before);     // LF
  CHECK(t[2].newline_before);     // un commentaire multi-ligne VAUT une fin de ligne
  CHECK(!t[3].newline_before);    // un commentaire sur une ligne ne la vaut pas
  CHECK(t[4].newline_before);     // U+2028 est une fin de ligne
}

TEST(web_js_lexer_reads_a_slash_according_to_the_goal_it_is_given) {
  const auto div = tous(u"/b/g", Goal::Division);
  CHECK(div[0].tok == Tok::Punct);
  CHECK(div[0].punct == Punct::Slash);
  const auto re = tous(u"/b[/]\\/c/gi", Goal::RegExp);
  REQUIRE(re[0].tok == Tok::Regex);
  CHECK(re[0].text == u"b[/]\\/c");   // le `/` d'une classe et le `\/` échappé ne ferment pas
  CHECK(re[0].flags == u"gi");
}

TEST(web_js_lexer_treats_html_comment_markers_as_line_comments) {
  const auto t = tous(u"<!-- vieux\nx = 1;\n--> fin\ny");
  // <!-- vieux  ;  x = 1 ;  --> fin  ;  y
  REQUIRE(t.size() >= 6);
  CHECK(t[0].tok == Tok::Ident);
  CHECK(t[0].text == u"x");
  CHECK(t[4].tok == Tok::Ident);
  CHECK(t[4].text == u"y");
}

TEST(web_js_lexer_does_not_read_a_mid_line_arrow_as_a_comment) {
  const auto t = tous(u"a-->b");                 // a-- > b : PAS un commentaire
  REQUIRE(t.size() >= 4);
  CHECK(t[1].punct == Punct::MinusMinus);
  CHECK(t[2].punct == Punct::Gt);
}

TEST(web_js_lexer_reads_an_escaped_identifier_and_recognises_keywords) {
  const auto t = tous(u"\\u0061bc typeof café class");
  CHECK(t[0].tok == Tok::Ident);
  CHECK(t[0].text == u"abc");
  CHECK(t[1].tok == Tok::Keyword);
  CHECK(t[1].kw == Kw::Typeof);
  CHECK(t[2].tok == Tok::Ident);              // non ASCII accepté
  CHECK(t[3].tok == Tok::Keyword);            // réservé pour l'avenir : l'analyseur refusera
  CHECK(t[3].kw == Kw::Class);
}

TEST(web_js_lexer_splits_a_template_into_head_and_tail) {
  Lexer lx(u"`a${x}b`");
  Interrupt in;
  const Token h = lx.jeton_suivant(Goal::RegExp, in);
  REQUIRE(h.tok == Tok::TemplateHead);
  CHECK(h.text == u"a");
  const Token x = lx.jeton_suivant(Goal::Division, in);
  CHECK(x.text == u"x");
  const Token rb = lx.jeton_suivant(Goal::Division, in);
  REQUIRE(rb.punct == Punct::RBrace);
  const Token tl = lx.suite_de_gabarit(in);
  REQUIRE(tl.tok == Tok::TemplateTail);
  CHECK(tl.text == u"b");
}

TEST(web_js_lexer_stops_on_an_interrupt_between_two_tokens) {
  std::u16string src;
  for (int i = 0; i < 200000; ++i) src += u"a ";
  Lexer lx(src);
  Interrupt in([] { return true; });
  in.request_stop();
  const Token t = lx.jeton_suivant(Goal::RegExp, in);
  CHECK(t.tok == Tok::Interrupted);
}
```

- [ ] **Step 2 : rouge** (compilation).
- [ ] **Step 3 : implémenter `lexer.hpp`/`.cpp`, et l'ajouter à `js.hpp`.**
- [ ] **Step 4 : Release puis Debug, tout vert.**
- [ ] **Step 5 : discrimination.** (a) Accumuler les décimales en double au lieu de `strtod` : le
  cas des nombres rougit sur `9007199254740993` ; (b) ne pas poser `newline_before` pour un
  `/* */` multi-ligne : le cas de l'ASI rougit ; (c) retirer le poll : le cas de l'interruption
  rougit. Restaurer (`git checkout -- … && touch …`).
- [ ] **Step 6 : noms.** `for n in jeton_suivant suite_de_gabarit rembobiner is_line_terminator
  is_js_whitespace; do …; done` → 0 hors de `src/web/js/`. ⚠️ `Tok`, `Kw`, `Punct`, `Token`,
  `Goal` : vérifier qu'aucun **type** homonyme n'existe déjà sous `sshos::web` (`grep -rn
  'struct Token\|enum class Tok\b' src/`), sinon renommer.
- [ ] **Step 7 : commit.**

```bash
git add src/web/js/lexer.hpp src/web/js/lexer.cpp src/web/js/js.hpp tests/test_web_js_lexer.cpp
git commit -m "feat(js): le lexeur, avec les fins de ligne de l'ASI et un poll par jeton

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 5 : l'arbre jetable et l'analyseur descendant borné

**Files :**
- Create : `src/web/js/ast.hpp`, `src/web/js/ast_parser.hpp`, `src/web/js/ast_parser.cpp`
- Test : `tests/test_web_js_parser.cpp`

**⚠️ Le piège que la spec ne nommait pas, et que cette tâche ferme.** La profondeur de récursion de
l'**analyseur** n'est pas la profondeur de l'**arbre** : `a+a+a+…` (cent mille fois, du code
minifié qui concatène) s'analyse par une **boucle** — aucune récursion, `kMaxNestingDepth`
n'est jamais touchée — et produit une **épine gauche de cent mille nœuds**. Un compilateur qui la
descend récursivement, ou un arbre de `unique_ptr` dont la destruction cascade, meurt dessus. Deux
réponses, toutes deux posées ici :

1. **L'arbre est une ARÈNE** — `std::vector<Node>` et des indices `uint32_t`. Sa destruction n'est
   jamais récursive.
2. **Toute chaîne gauche-associative** (binaire, logique, virgule, membre, appel, indexation) est
   **compilée par une boucle** (tâche 6), jamais par récursion. Elle n'entre donc pas dans la
   borne : rejeter une page parce qu'elle concatène trois cents chaînes serait un faux refus.

`kMaxNestingDepth = 256` ne compte que l'**imbrication réelle** : `(`, `[`, `{`, préfixe unaire,
conditionnelle, affectation (associative **à droite** : `a=a=a=…` récurse), corps de fonction,
instruction imbriquée.

**Interfaces :**

```cpp
// src/web/js/ast.hpp -- L'ARBRE JETABLE. Il ne vit pas dans le tas JS, il
// n'est jamais visible d'un script, il est détruit à la fin de compile().
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace sshos::web::js {

inline constexpr uint32_t kNone = 0xFFFFFFFFu;

enum class NodeKind : uint8_t {
  // Expressions
  Number, String, Template, Regex, Ident, This, Null, True, False,
  ArrayLit,    // list = éléments, kNone pour un trou ([1,,2])
  ObjectLit,   // list = Prop
  Prop,        // str = clé ; a = valeur ; op = Init | Getter | Setter
  Function,    // voir FunFlag ; str = nom ou kNone ; list = paramètres (indices de chaînes) ; a = Block
  Member,      // a = objet ; str = nom
  Index,       // a = objet ; b = clé
  Call,        // a = appelé ; list = arguments
  New,         // a = constructeur ; list = arguments
  Unary,       // op ; a
  Update,      // op (PreInc PreDec PostInc PostDec) ; a
  Binary,      // op ; a ; b
  Logical,     // op (And Or) ; a ; b
  Conditional, // a ? b : c
  Assign,      // op (Assign, ou l'opérateur composé) ; a = cible ; b = valeur
  Sequence,    // list
  // Instructions
  Program,     // list ; flags : Strict
  VarDecl,     // op = Var | Let | Const ; list = Declarator
  Declarator,  // str = nom ; a = initialiseur ou kNone
  FunctionDecl,// comme Function
  ExprStmt, Block, Empty, Debugger,
  If,          // a ; b ; c (else ou kNone)
  For,         // a = init (VarDecl ou expression ou kNone) ; b = test ; c = mise à jour ; d = corps
  ForIn,       // a = VarDecl à UN déclarateur, ou cible ; b = objet ; c = corps
  While, DoWhile,           // a = test ; b = corps
  Continue, Break,          // str = étiquette ou kNone
  Return,                   // a ou kNone
  With,                     // a = objet ; b = corps
  Switch,                   // a = discriminant ; list = Case
  Case,                     // a = test (kNone : default) ; list = instructions
  Labeled,                  // str = étiquette ; a
  Throw,                    // a
  Try,                      // a = bloc ; str = paramètre de catch ou kNone ; b = bloc catch ou kNone ; c = finally ou kNone
};

enum class AstOp : uint8_t {
  None,
  Add, Sub, Mul, Div, Mod, Shl, Shr, Ushr, BitAnd, BitOr, BitXor,
  Eq, Ne, StrictEq, StrictNe, Lt, Gt, Le, Ge, In, InstanceOf,
  And, Or,
  Neg, Plus, Not, BitNot, Typeof, Void, Delete,
  PreInc, PreDec, PostInc, PostDec,
  Assign,                       // affectation simple ; un composé porte l'opérateur binaire
  Var, Let, Const,              // VarDecl
  Init, Getter, Setter,         // Prop
};

enum FunFlag : uint8_t {
  kFunExpression = 1,           // expression de fonction (son nom lie dans SA portée)
  kFunArrow = 2,                // `this` et `arguments` LEXICAUX
  kFunStrict = 4,               // directive reconnue -- sémantique NON appliquée (§5.3)
  kFunUsesArguments = 8,        // le corps mentionne l'identifiant `arguments`
  kFunHasDirectEval = 16,       // le corps contient un appel `eval(…)` -- D.2 m30 : alors
                                // `arguments` est construit même sans mention
  kFunConciseBody = 32,         // fléchée `x => expr` : a = l'expression, pas un Block
};

struct Node {
  NodeKind kind;
  AstOp op = AstOp::None;
  uint8_t flags = 0;
  uint32_t a = kNone, b = kNone, c = kNone, d = kNone;
  uint32_t str = kNone;         // index dans Ast::strings
  double num = 0;
  uint32_t line = 0, col = 0;
  std::vector<uint32_t> list;   // fils variadiques (indices de nœuds, ou de chaînes pour les paramètres)
};

struct Ast {
  std::vector<Node> nodes;
  std::vector<std::u16string> strings;
  uint32_t root = kNone;
};

}  // namespace sshos::web::js
```

```cpp
// src/web/js/ast_parser.hpp
#pragma once
#include <string>
#include <string_view>
#include "web/engine/interrupt.hpp"
#include "web/js/ast.hpp"
#include "web/js/lexer.hpp"

namespace sshos::web::js {

// ⚠️ NON MESURÉE (§16.1). La même valeur, et le même esprit, que
// TreeBuilder::kMaxProfondeur. Elle borne aussi la profondeur JSON (phase B)
// et l'imbrication d'un motif (satellite R1).
inline constexpr size_t kMaxNestingDepth = 256;

struct ParseError {
  std::u16string message;       // en français, NOMMÉ : il devient une rangée visible
  uint32_t line = 0, col = 0;
  bool interrupted = false;     // vrai si l'analyse a été coupée par Interrupt, pas par une faute
};

class AstParser {
 public:
  explicit AstParser(std::u16string_view source);
  // FAUX sur erreur ; `err` est alors TOUJOURS renseignée. Consulte `in` À
  // CHAQUE NŒUD (via le lexeur, à chaque jeton). La compilation n'est PAS
  // reprenable (§8) : une interruption ABANDONNE, et l'appelant recompile.
  [[nodiscard]] bool parse_program(Ast& out, Interrupt& in, ParseError& err);
  // Pour `new Function(p, corps)` (phase B) : la liste de paramètres et le
  // corps sont analysés comme ceux d'une fonction.
  [[nodiscard]] bool parse_function_parts(std::u16string_view params, Ast& out,
                                          Interrupt& in, ParseError& err);

 private:
  Lexer lx_;
  size_t profondeur_ = 0;
};

// Rendu S-EXPRESSION de l'arbre, POUR LES TESTS : « (+ 1 (* 2 3)) ». Suffixé
// _for_tests ; balayage.py signalera le jour où plus aucun test ne le lit.
[[nodiscard]] std::string ast_to_sexpr_for_tests(const Ast& ast);

}  // namespace sshos::web::js
```

**Règles qui mordent, pour l'implémenteur :**

- **ASI complète (§5.1)** : un `;` est inséré quand le jeton suivant est `}`, `Eof`, ou porte
  `newline_before` ; **et** dans les productions **restreintes** : `return`, `break`, `continue`,
  `throw` suivis d'une fin de ligne (pour `throw`, c'est une **erreur**, pas un `;`), et `++`/`--`
  **postfixes** précédés d'une fin de ligne (`a\n++b` vaut `a; ++b`). **Jamais** d'insertion dans
  l'en-tête d'un `for`. **Pas** d'insertion devant `(` ou `[` : `x\n(1)` est un **appel**.
- **Le but du lexeur** : `Goal::RegExp` en position d'**opérande** (début d'expression, après un
  opérateur, `(`, `,`, `=`, `:`, `[`, `!`, `?`, `{`, `}`, `;`, un mot-clé comme `return`/`typeof`),
  `Goal::Division` après une **valeur** (identifiant, nombre, chaîne, `)`, `]`, `this`).
- **Fonctions fléchées** : analyser `(` … `)` comme une expression ; si `=>` suit, **réinterpréter**
  l'expression en liste de paramètres (un `Ident`, ou une `Sequence` d'`Ident` ; `()` vide est
  reconnu explicitement). Tout autre contenu est une erreur nommée. `x => …` : identifiant puis
  `=>`. Le corps est un bloc, ou une **expression** (`kFunConciseBody`).
- **`let`/`const`** : `let` en tête d'instruction **suivi d'un identifiant** ouvre une
  déclaration ; sinon c'est un identifiant ordinaire. `const` sans initialiseur est une erreur.
- **Refus nommés (§5.2)** : `class`, `extends`, `super`, `import`, `export`, `enum` (mots
  réservés), `function*`, `yield` en position d'opérateur, `async function`, `...`, un motif
  `{a,b} =`/`[a,b] =`, `for (… of …)` → message « `X` n'existe pas au jalon 3 », avec ligne et
  colonne. ⚠️ `Map`, `Set`, `Symbol`, `Promise`, `Proxy`, `Reflect`, `WeakMap` sont des
  **identifiants ordinaires** (§5.2) : l'analyseur ne les connaît pas.
- **`kFunUsesArguments`** : posé si l'identifiant `arguments` apparaît dans le corps **hors** des
  fonctions **non fléchées** imbriquées (une fléchée voit l'`arguments` de son englobante).
  **`kFunHasDirectEval`** : posé sur toute fonction dont le corps contient `eval(…)` (appel
  direct par le nom nu), y compris dans une fléchée imbriquée.
- **La directive** `"use strict"` : une `ExprStmt` de chaîne littérale **en tête** de programme
  ou de corps, écrite **sans échappement**, pose `kFunStrict` ; elle n'a **aucun** autre effet
  (§5.3).

- [ ] **Step 1 : les cas.** `tests/test_web_js_parser.cpp` :

```cpp
#include <stdexcept>
#include <string>
#include "harness.hpp"
#include "web/engine/interrupt.hpp"
#include "web/js/js.hpp"

using namespace sshos::web;
using namespace sshos::web::js;

namespace {
std::string sx(std::u16string_view src) {
  AstParser p(src);
  Ast ast;
  Interrupt in;
  ParseError err;
  if (!p.parse_program(ast, in, err)) return "ERREUR";
  return ast_to_sexpr_for_tests(ast);
}
ParseError erreur(std::u16string_view src) {   // PAS de REQUIRE : fonction non void
  AstParser p(src);
  Ast ast;
  Interrupt in;
  ParseError err;
  if (p.parse_program(ast, in, err)) throw std::runtime_error("analyse reussie la ou une erreur etait attendue");
  return err;
}
std::u16string repete(std::u16string_view s, int n) {
  std::u16string r;
  for (int i = 0; i < n; ++i) r += s;
  return r;
}
bool contient(const std::u16string& s, std::u16string_view m) { return s.find(m) != std::u16string::npos; }
}  // namespace

// LE FORMAT DE ast_to_sexpr_for_tests, fixé par ces cas : un programme, comme
// un bloc, est la suite de ses instructions séparées par « ; » ; un corps de
// fonction est un (block …) ; une ExprStmt est son expression nue ; un
// opérateur est son symbole JavaScript ; une chaîne est entre guillemets.
TEST(web_js_parser_respects_precedence_and_associativity) {
  CHECK_EQ(sx(u"1+2*3"), std::string("(+ 1 (* 2 3))"));
  CHECK_EQ(sx(u"a-b-c"), std::string("(- (- a b) c)"));
  CHECK_EQ(sx(u"a=b=c"), std::string("(= a (= b c))"));
  CHECK_EQ(sx(u"a||b&&c"), std::string("(|| a (&& b c))"));
  CHECK_EQ(sx(u"!a.b"), std::string("(! (. a b))"));
  CHECK_EQ(sx(u"new F(1).g"), std::string("(. (new F 1) g)"));
  CHECK_EQ(sx(u"a?b:c?d:e"), std::string("(? a b (? c d e))"));
}

TEST(web_js_parser_inserts_semicolons_where_es51_says_and_only_there) {
  CHECK_EQ(sx(u"function f(){ return\n1 }"), std::string("(function f () (block (return); 1))"));
  CHECK_EQ(sx(u"a\n++b"), std::string("a; (++pre b)"));
  CHECK_EQ(sx(u"x\n(1)"), std::string("(call x 1)"));          // PAS d'insertion devant (
  CHECK_EQ(sx(u"a = b\n[0]"), std::string("(= a (index b 0))"));
  CHECK_EQ(sx(u"{ 1\n2 } 3"), std::string("(block 1; 2); 3"));
  CHECK(sx(u"for (a\nb;;) ;") == "ERREUR");                     // jamais dans un en-tête de for
}

TEST(web_js_parser_refuses_a_throw_followed_by_a_newline) {
  const ParseError e = erreur(u"throw\nnew Error()");
  CHECK_EQ(e.line, 1u);
}

TEST(web_js_parser_gives_the_lexer_the_right_goal_for_a_slash) {
  CHECK_EQ(sx(u"x = /a/g"), std::string("(= x /a/g)"));
  CHECK_EQ(sx(u"a / b / c"), std::string("(/ (/ a b) c)"));
  CHECK_EQ(sx(u"if (x) /re/.test(y)"), std::string("(if x (call (. /re/ test) y))"));
}

TEST(web_js_parser_reads_arrow_functions_and_templates) {
  CHECK_EQ(sx(u"(a, b) => a + b"), std::string("(=> (a b) (+ a b))"));
  CHECK_EQ(sx(u"x => x"), std::string("(=> (x) x)"));
  CHECK_EQ(sx(u"() => { return 1 }"), std::string("(=> () (block (return 1)))"));
  CHECK_EQ(sx(u"`a${x}b${y}`"), std::string("(template \"a\" x \"b\" y \"\")"));
}

TEST(web_js_parser_reads_let_as_a_declaration_only_before_an_identifier) {
  CHECK_EQ(sx(u"let x = 1"), std::string("(let (x 1))"));
  CHECK_EQ(sx(u"let = 2"), std::string("(= let 2)"));            // `let` reste un identifiant en ES5
  CHECK(sx(u"const y") == "ERREUR");
}

TEST(web_js_parser_refuses_later_syntax_by_name) {
  CHECK(contient(erreur(u"class A {}").message, u"class"));
  CHECK(contient(erreur(u"function* g(){}").message, u"function*"));
  CHECK(contient(erreur(u"f(...xs)").message, u"..."));
  CHECK(contient(erreur(u"for (x of xs) {}").message, u"of"));
  CHECK(contient(erreur(u"var {a, b} = o").message, u"destructuration"));
}

TEST(web_js_parser_does_not_know_later_globals) {
  CHECK_EQ(sx(u"typeof Map === 'undefined'"), std::string("(=== (typeof Map) \"undefined\")"));
  CHECK_EQ(sx(u"var Set = {}"), std::string("(var (Set (object)))"));
}

TEST(web_js_parser_flags_arguments_and_direct_eval) {
  AstParser p(u"function f(){ return eval('arguments[0]') } function g(){ return arguments }"
              u" function h(){ return () => arguments }");
  Ast ast;
  Interrupt in;
  ParseError err;
  REQUIRE(p.parse_program(ast, in, err));
  const Node& prog = ast.nodes[ast.root];
  REQUIRE_EQ(prog.list.size(), size_t(3));
  const Node& f = ast.nodes[prog.list[0]];
  const Node& g = ast.nodes[prog.list[1]];
  const Node& h = ast.nodes[prog.list[2]];
  CHECK((f.flags & kFunHasDirectEval) != 0);
  CHECK((f.flags & kFunUsesArguments) == 0);    // l'occurrence est dans une CHAÎNE
  CHECK((g.flags & kFunUsesArguments) != 0);
  CHECK((h.flags & kFunUsesArguments) != 0);    // la fléchée voit l'arguments de h
}

TEST(web_js_parser_recognises_the_strict_directive_without_applying_it) {
  AstParser p(u"'use strict'; x = 1");
  Ast ast;
  Interrupt in;
  ParseError err;
  REQUIRE(p.parse_program(ast, in, err));
  CHECK((ast.nodes[ast.root].flags & kFunStrict) != 0);
}

// REVIEW FOCUS N° 1 : une source hostile COURTE contre la récursion.
TEST(web_js_parser_a_hundred_thousand_nested_parens_is_a_named_refusal_not_a_crash) {
  const ParseError e = erreur(repete(u"(", 100000) + u"1" + repete(u")", 100000));
  CHECK(contient(e.message, u"imbrication"));
}

TEST(web_js_parser_a_hundred_thousand_nested_arrays_is_a_named_refusal) {
  const ParseError e = erreur(repete(u"[", 100000) + repete(u"]", 100000));
  CHECK(contient(e.message, u"imbrication"));
}

TEST(web_js_parser_a_right_associative_chain_counts_as_nesting) {
  const ParseError e = erreur(repete(u"a=", 100000) + u"1");
  CHECK(contient(e.message, u"imbrication"));
}

TEST(web_js_parser_a_long_left_associative_chain_is_NOT_refused) {
  // Du code minifié concatène des centaines de chaînes. Une épine gauche est
  // analysée par une BOUCLE : la refuser serait un faux refus.
  CHECK(sx(u"a" + repete(u"+a", 100000)) != "ERREUR");
  CHECK(sx(u"a" + repete(u".b", 100000)) != "ERREUR");
}

TEST(web_js_parser_stops_on_an_interrupt) {
  std::u16string src;
  for (int i = 0; i < 100000; ++i) src += u"x;";
  AstParser p(src);
  Ast ast;
  Interrupt in;
  in.request_stop();
  ParseError err;
  CHECK(!p.parse_program(ast, in, err));
  CHECK(err.interrupted);
}
```

- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : implémenter** (une fonction par niveau de précédence d'ES5.1 §11 ; les niveaux
  binaires sont des **boucles** ; `profondeur_` est incrémentée par un RAII `Imbrication` qui rend
  une erreur nommée « imbrication trop profonde (256 niveaux au plus) » au-delà de la borne).
  Ajouter `ast.hpp` et `ast_parser.hpp` à `js.hpp`.
- [ ] **Step 4 : Release ET Debug.** ⚠️ **Le cas des cent mille parenthèses DOIT passer en Debug
  (`-O0` + ASan)**, où les trames sont bien plus grosses : c'est là qu'une borne trop haute se voit.
  S'il tue le processus ouvrier, la borne est trop haute **pour cette pile** — mesurer la profondeur
  réelle qui casse (`ulimit -s` et une dichotomie sur le nombre de parenthèses), la consigner au
  rapport, et **ne pas** remonter la limite de pile pour faire passer le cas.
- [ ] **Step 5 : discrimination.** (a) Retirer le RAII `Imbrication` : les trois cas d'imbrication
  tuent le processus ouvrier ; (b) compter les niveaux binaires dans la borne : le cas
  « left-associative chain » rougit (faux refus) ; (c) insérer un `;` devant `(` sur fin de ligne :
  le cas de l'ASI rougit.
- [ ] **Step 6 : noms** (`parse_program`, `parse_function_parts`, `ast_to_sexpr_for_tests`, et les
  types `Ast`, `Node`, `NodeKind`, `AstOp`, `ParseError` : `grep -rn 'struct Node\b\|class Node\b\|struct ParseError' src/`).
- [ ] **Step 7 : commit.**

```bash
git add src/web/js/ast.hpp src/web/js/ast_parser.hpp src/web/js/ast_parser.cpp src/web/js/js.hpp \
        tests/test_web_js_parser.cpp
git commit -m "feat(js): l'arbre en arene et l'analyseur descendant borne a 256 niveaux

Une chaine gauche-associative est une boucle, pas une imbrication : elle n'est
ni recursive ni refusee.

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 6 : le compilateur, le `Chunk`, et la table d'opcodes à taille déduite

**Files :**
- Create : `src/web/js/opcode.hpp`, `src/web/js/chunk.hpp`, `src/web/js/chunk.cpp`,
  `src/web/js/compiler.hpp`, `src/web/js/compiler.cpp`
- Modify : `src/web/js/value.hpp` (`CellKind::Chunk`), `src/web/js/heap.hpp/.cpp`
  (`new_chunk()`, branches `Chunk` de `detruire()` et `tracer_enfants()`), `src/web/js/js.hpp`
- Test : `tests/test_web_js.cpp` (cas de compilation)

**Le jeu d'instructions de la phase A — liste CLOSE, avec la pile avant → après.** Un opérande
`u32` est en petit-boutien sur quatre octets ; `u8` sur un. Une **cible** de saut est un décalage
**absolu** dans le code (plus simple à recoudre qu'un relatif, et le code d'un `Chunk` ne dépasse
pas 4 Gio).

| Opcode | Opérandes | Pile | Sens |
|---|---|---|---|
| `Undef` `Null` `True` `False` | — | → v | littéraux |
| `Const` | u32 constante | → v | nombre ou chaîne de la table du `Chunk` |
| `Pop` | — | v → | |
| `Dup` | — | v → v v | |
| `Dup2` | — | a b → a b a b | affectation composée sur `o[k]` |
| `Insert` | u8 n | … x₁ … xₙ v → … v x₁ … xₙ | descend le sommet sous n valeurs (suffixe `o.p++`) |
| `GetName` | u32 nom | → v | `ReferenceError` nommé si introuvable |
| `GetNameCall` | u32 nom | → f this | `this` = l'objet d'un maillon `with`, sinon `undefined` |
| `TypeofName` | u32 nom | → s | `typeof x` sur un nom introuvable rend `"undefined"`, sans lever |
| `SetName` | u32 nom | v → v | introuvable : crée une globale (non strict, §5.3) ; `const` : `TypeError` |
| `DeleteName` | u32 nom | → b | |
| `DeclLexical` | u32 nom, u8 const | → | liaison **non initialisée** dans le maillon courant (zone morte) |
| `InitLexical` | u32 nom | v → | initialise ; une lecture avant lève `ReferenceError` |
| `GetProp` | u32 nom | o → v | **peut pousser une trame** (accesseur ; §9.4) |
| `SetProp` | u32 nom | o v → v | idem |
| `GetElem` | — | o k → v | idem, et la clé calculée |
| `SetElem` | — | o k v → v | idem |
| `DeleteProp` | u32 nom | o → b | |
| `DeleteElem` | — | o k → b | |
| `In` | — | k o → b | ⚠️ coerce l'opérande **gauche** (§9.4) |
| `InstanceOf` | — | v F → b | |
| `Add` `Sub` `Mul` `Div` `Mod` | — | a b → r | `Add` : ToPrimitive des deux, **dans l'ordre de la source** |
| `Shl` `Shr` `Ushr` `BitAnd` `BitOr` `BitXor` | — | a b → r | |
| `Neg` `ToNumber` `BitNot` `Not` `Typeof` | — | v → r | `ToNumber` sert au `+` unaire et aux `++`/`--` |
| `Inc` `Dec` | — | n → n±1 | sur un **nombre** déjà converti |
| `ToStringOp` | — | v → s | substitutions de gabarit (`ToString`, pas `ToPrimitive` défaut) |
| `Eq` `Ne` `StrictEq` `StrictNe` | — | a b → b | |
| `Lt` `Gt` `Le` `Ge` | — | a b → b | ⚠️ coercition dans l'ordre **de la source** (D.2 m26) |
| `Jump` | u32 cible | → | |
| `JumpIfFalse` `JumpIfTrue` | u32 cible | v → | |
| `JumpIfFalseKeep` `JumpIfTrueKeep` | u32 cible | v → v (saut) ou → (suite) | `&&`, `\|\|` |
| `Call` | u8 n | f this a₁…aₙ → r | |
| `CallEval` | u8 n | f this a₁…aₙ → r | émis quand l'appelé est le **nom nu** `eval` ; direct si `f` est l'`eval` intrinsèque (tâche 8), appel ordinaire sinon |
| `New` | u8 n | F a₁…aₙ → o | |
| `Return` | — | v → | |
| `Throw` | — | v → | |
| `This` | — | → v | |
| `NewObject` | — | → o | |
| `NewArray` | — | → a | |
| `InitElem` | u32 indice | a v → a | élément de littéral (les trous sont sautés) |
| `SetArrayLength` | u32 n | a → a | trous de queue : `[1,,]` |
| `InitProp` | u32 nom | o v → o | définition **propre** (ignore les accesseurs hérités) |
| `InitGetter` `InitSetter` | u32 nom | o f → o | |
| `Closure` | u32 gabarit | → f | |
| `PushBlockScope` | — | → | maillon déclaratif |
| `PushWith` | — | o → | maillon `with` ; `null`/`undefined` → `TypeError` |
| `PopScope` | — | → | |
| `TryBegin` | u32 cible du catch | → | pose un gestionnaire (tâche 9) |
| `TryEnd` | — | → | le retire |
| `PushCatchScope` | u32 nom | e → | lie l'exception dans un maillon déclaratif neuf |
| `ForInPrepare` | — | o → o clés 0 | `clés` est un `Arr` des noms énumérables, prototypes compris, sans doublon |
| `ForInNext` | u32 sortie | o clés i → o clés i+1 k (ou saut) | saute une clé **supprimée** entre-temps |
| `SetCompletion` | — | v → | la valeur de complétion d'un programme ou d'un `eval` |
| `End` | — | → | fin de programme : rend la complétion |

⚠️ **Les opcodes ne sont pas tous exécutés à la tâche 7** : `TryBegin`/`TryEnd`/`PushCatchScope`
et `Throw` à la tâche 9 ; `PushWith`, `GetNameCall` (sa moitié `with`), `CallEval`, et les
liaisons lexicales à la tâche 8. **L'oracle O6 (phase B) exigera qu'ils soient tous émis ET
exécutés** ; d'ici là, chaque tâche qui en livre un livre aussi le cas qui l'exécute.

**Interfaces :**

```cpp
// src/web/js/opcode.hpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>

namespace sshos::web::js {

enum class Op : uint8_t {
  Undef, Null, True, False, Const, Pop, Dup, Dup2, Insert,
  GetName, GetNameCall, TypeofName, SetName, DeleteName, DeclLexical, InitLexical,
  GetProp, SetProp, GetElem, SetElem, DeleteProp, DeleteElem, In, InstanceOf,
  Add, Sub, Mul, Div, Mod, Shl, Shr, Ushr, BitAnd, BitOr, BitXor,
  Neg, ToNumber, BitNot, Not, Typeof, Inc, Dec, ToStringOp,
  Eq, Ne, StrictEq, StrictNe, Lt, Gt, Le, Ge,
  Jump, JumpIfFalse, JumpIfTrue, JumpIfFalseKeep, JumpIfTrueKeep,
  Call, CallEval, New, Return, Throw, This,
  NewObject, NewArray, InitElem, SetArrayLength, InitProp, InitGetter, InitSetter,
  Closure, PushBlockScope, PushWith, PopScope,
  TryBegin, TryEnd, PushCatchScope, ForInPrepare, ForInNext,
  SetCompletion, End,
  kCount
};

enum class Operande : uint8_t { Aucun, U8, U32 };
struct OpInfo { std::string_view nom; Operande operande; };

// ⚠️ TABLEAU C À TAILLE DÉDUITE DE L'INITIALISATEUR (§6.3 de la spec) : avec
// std::array<OpInfo, Op::kCount> l'assertion ci-dessous serait TAUTOLOGIQUE --
// mesuré : trois opcodes, deux lignes, elle passait, et l'opcode surnuméraire
// recevait operande == Aucun, donc le décodeur lisait son opérande comme
// l'opcode suivant.
inline constexpr OpInfo kOpInfo[] = {
  {"Undef", Operande::Aucun}, {"Null", Operande::Aucun}, {"True", Operande::Aucun},
  {"False", Operande::Aucun}, {"Const", Operande::U32}, {"Pop", Operande::Aucun},
  {"Dup", Operande::Aucun}, {"Dup2", Operande::Aucun}, {"Insert", Operande::U8},
  {"GetName", Operande::U32}, {"GetNameCall", Operande::U32}, {"TypeofName", Operande::U32},
  {"SetName", Operande::U32}, {"DeleteName", Operande::U32}, {"DeclLexical", Operande::U32},
  {"InitLexical", Operande::U32},
  {"GetProp", Operande::U32}, {"SetProp", Operande::U32}, {"GetElem", Operande::Aucun},
  {"SetElem", Operande::Aucun}, {"DeleteProp", Operande::U32}, {"DeleteElem", Operande::Aucun},
  {"In", Operande::Aucun}, {"InstanceOf", Operande::Aucun},
  {"Add", Operande::Aucun}, {"Sub", Operande::Aucun}, {"Mul", Operande::Aucun},
  {"Div", Operande::Aucun}, {"Mod", Operande::Aucun}, {"Shl", Operande::Aucun},
  {"Shr", Operande::Aucun}, {"Ushr", Operande::Aucun}, {"BitAnd", Operande::Aucun},
  {"BitOr", Operande::Aucun}, {"BitXor", Operande::Aucun},
  {"Neg", Operande::Aucun}, {"ToNumber", Operande::Aucun}, {"BitNot", Operande::Aucun},
  {"Not", Operande::Aucun}, {"Typeof", Operande::Aucun}, {"Inc", Operande::Aucun},
  {"Dec", Operande::Aucun}, {"ToStringOp", Operande::Aucun},
  {"Eq", Operande::Aucun}, {"Ne", Operande::Aucun}, {"StrictEq", Operande::Aucun},
  {"StrictNe", Operande::Aucun}, {"Lt", Operande::Aucun}, {"Gt", Operande::Aucun},
  {"Le", Operande::Aucun}, {"Ge", Operande::Aucun},
  {"Jump", Operande::U32}, {"JumpIfFalse", Operande::U32}, {"JumpIfTrue", Operande::U32},
  {"JumpIfFalseKeep", Operande::U32}, {"JumpIfTrueKeep", Operande::U32},
  {"Call", Operande::U8}, {"CallEval", Operande::U8}, {"New", Operande::U8},
  {"Return", Operande::Aucun}, {"Throw", Operande::Aucun}, {"This", Operande::Aucun},
  {"NewObject", Operande::Aucun}, {"NewArray", Operande::Aucun}, {"InitElem", Operande::U32},
  {"SetArrayLength", Operande::U32}, {"InitProp", Operande::U32}, {"InitGetter", Operande::U32},
  {"InitSetter", Operande::U32},
  {"Closure", Operande::U32}, {"PushBlockScope", Operande::Aucun}, {"PushWith", Operande::Aucun},
  {"PopScope", Operande::Aucun},
  {"TryBegin", Operande::U32}, {"TryEnd", Operande::Aucun}, {"PushCatchScope", Operande::U32},
  {"ForInPrepare", Operande::Aucun}, {"ForInNext", Operande::U32},
  {"SetCompletion", Operande::Aucun}, {"End", Operande::Aucun},
};
static_assert(std::size(kOpInfo) == static_cast<size_t>(Op::kCount),
              "un opcode neuf sans sa ligne de table NE COMPILE PAS");
inline constexpr size_t kOpCount = static_cast<size_t>(Op::kCount);

// La longueur totale d'une instruction (opcode + opérande).
[[nodiscard]] constexpr size_t op_length(Op op) {
  switch (kOpInfo[static_cast<size_t>(op)].operande) {
    case Operande::Aucun: return 1;
    case Operande::U8: return 2;
    case Operande::U32: return 5;
  }
  return 1;
}

}  // namespace sshos::web::js
```

```cpp
// src/web/js/chunk.hpp
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "web/js/ast.hpp"        // FunFlag
#include "web/js/object.hpp"
#include "web/js/value.hpp"

namespace sshos::web::js {

// LE GABARIT D'UNE FONCTION -- ce que `Closure` instancie, et ce que l'entrée
// dans la fonction lit pour la REMONTÉE (hoisting) : ES5.1 §10.5.
struct FunctionTemplate {
  uint32_t entree = 0;                 // décalage du premier opcode du corps
  Str* nom = nullptr;                  // nullptr : anonyme
  std::vector<Str*> parametres;        // internés
  std::vector<Str*> vars;              // déclarations `var` remontées (sans doublon)
  std::vector<uint32_t> fonctions;     // gabarits des déclarations de fonction, remontées
  uint8_t flags = 0;                   // FunFlag (ast.hpp)
  uint32_t ligne = 0;
};

class Chunk final : public Cell {
 public:
  std::vector<uint8_t> code;
  std::vector<Value> constantes;       // nombres et chaînes -- TRACÉES par le marqueur
  std::vector<FunctionTemplate> gabarits;   // [0] = le programme lui-même
  // (décalage, ligne) croissants : la ligne d'un pc pour les messages d'erreur.
  std::vector<std::pair<uint32_t, uint32_t>> lignes;
  [[nodiscard]] uint32_t line_of(uint32_t pc) const;

 private:
  friend class Heap;
  Chunk() : Cell(CellKind::Chunk) {}
};

// LE DÉSASSEMBLAGE, POUR LES TESTS : une instruction par ligne,
// « Nom » ou « Nom opérande », les noms et chaînes de la table affichés en
// clair (`GetName x`, `Const "a"`, `Const 2`).
[[nodiscard]] std::string disassemble_for_tests(const Chunk& c);

}  // namespace sshos::web::js
```

```cpp
// src/web/js/compiler.hpp
#pragma once
#include <string>
#include <string_view>
#include "web/engine/interrupt.hpp"
#include "web/js/chunk.hpp"
#include "web/js/heap.hpp"

namespace sshos::web::js {

struct CompileError {
  std::u16string message;          // NOMMÉ : il devient une rangée visible
  uint32_t line = 0, col = 0;
  bool interrupted = false;
};

enum class CompileMode : uint8_t {
  Program,      // un <script> : `var` et fonctions remontés dans l'objet GLOBAL
  Eval,         // eval direct : `var` remontés dans le maillon VARIABLE de l'appelant (tâche 8)
};

class Compiler {
 public:
  // nullptr sur erreur ; `err` est alors TOUJOURS renseignée. Consulte `in`
  // (lexeur et analyseur à chaque jeton/nœud ; le compilateur à chaque
  // instruction). La compilation n'est PAS reprenable (§8 de la spec).
  //
  // ⚠️ Rendre un Chunk* NU est LÉGAL parce qu'aucune Vm ne tourne pendant
  // compile() : aucune collecte ne peut survenir (§9.2). L'appelant doit
  // l'enraciner AVANT toute exécution.
  [[nodiscard]] static Chunk* compile(Heap& h, std::u16string_view source, CompileMode mode,
                                      Interrupt& in, CompileError& err);
};

}  // namespace sshos::web::js
```

**Règles de compilation qui mordent :**

- **Chaînes gauche-associatives par une BOUCLE** : pour `Binary`/`Logical`/`Sequence`/`Member`/
  `Index`/`Call` dont l'opérande gauche est du même genre, descendre l'épine gauche **en
  empilant les nœuds dans un `std::vector`**, compiler la feuille la plus à gauche, puis
  dépiler en émettant chaque opérateur. C'est le jumeau du §5 de la tâche 5, et c'est ce qui
  rend `a+a+…` (cent mille) compilable sans récursion.
- **Appels** : `f(x)` → `GetNameCall f`, args, `Call n` ; `o.m(x)` → o, `Dup`, `GetProp m`,
  `Insert 1` (pile `f o`), args, `Call n` ; `o[k](x)` → o, `Dup`, k, `GetElem`, `Insert 1`, args,
  `Call n` ; tout autre appelé → appelé, `Undef`, args, `Call n` ; `eval(x)` → comme un nom, mais
  `CallEval n`.
- **Affectations** : `x = v` → v, `SetName x` ; `o.p = v` → o, v, `SetProp p` ; `o[k] = v` → o, k,
  v, `SetElem` ; composé `o.p += v` → o, `Dup`, `GetProp p`, v, `Add`, `SetProp p` ; suffixe
  `o.p++` → o, `Dup`, `GetProp p`, `ToNumber`, `Dup`, `Insert 2`, `Inc`, `SetProp p`, `Pop`
  (laisse l'**ancienne** valeur convertie, comme ES5.1 §11.3.1 l'exige).
- **Gabarits** : `` `a${x}b` `` → `Const "a"`, x, `ToStringOp`, `Add`, `Const "b"`, `Add`. ⚠️
  **`ToStringOp`, pas l'`Add` seul** : `Add` ferait `ToPrimitive` **par défaut**, et un objet dont
  `valueOf` diffère de `toString` (une `Date`) donnerait un résultat différent de la norme.
- **Littéraux d'expression régulière** : **refus nommé** « les expressions régulières arrivent
  avec le satellite RegExp » (`CompileError`, ligne et colonne). ⚠️ **ORPHELINE DE SENS
  INVERSE** : ce refus est **temporaire** — commentaire `⚠️ RETIRÉ PAR LE SATELLITE R4` sur place.
- **Remontée** : chaque `FunctionTemplate` collecte ses `var` (y compris ceux des blocs, des `for`,
  des `catch` — **pas** ceux des fonctions imbriquées) et ses déclarations de fonction, dans
  l'ordre de la source. Un `let`/`const` n'est **pas** remonté : `PushBlockScope` +
  `DeclLexical` en tête du bloc qui le déclare.
- **`break`/`continue`** : la pile des cibles du compilateur retient, pour chaque boucle ou
  étiquette, **combien de maillons de portée** ont été poussés depuis : un saut sortant émet
  autant de `PopScope` (et, tâche 9, autant de `TryEnd` et de copies de `finally`).
- **Les noms** des opcodes (`GetName`, `SetProp`…) passent par `Heap::intern` ; les **chaînes
  littérales** par `Heap::new_string` (contenu, jamais interné — §7.1). Chaque constante est
  tracée par la branche `Chunk` de `tracer_enfants()`, **avec** les noms et paramètres des
  gabarits.

- [ ] **Step 1 : les cas** (ajoutés à `tests/test_web_js.cpp`) :

```cpp
namespace {
std::string dis(Heap& h, std::u16string_view src) {
  Interrupt in;
  CompileError err;
  Chunk* c = Compiler::compile(h, src, CompileMode::Program, in, err);
  if (c == nullptr) return "ERREUR";
  return disassemble_for_tests(*c);
}
}  // namespace

TEST(web_js_compile_an_addition_is_two_constants_and_an_add) {
  Heap h;
  CHECK_EQ(dis(h, u"1+2"), std::string("Const 1\nConst 2\nAdd\nSetCompletion\nEnd\n"));
}

TEST(web_js_compile_a_method_call_keeps_its_receiver_as_this) {
  Heap h;
  CHECK_EQ(dis(h, u"o.m(1)"),
           std::string("GetName o\nDup\nGetProp m\nInsert 1\nConst 1\nCall 1\nSetCompletion\nEnd\n"));
}

TEST(web_js_compile_a_postfix_increment_leaves_the_old_converted_value) {
  Heap h;
  CHECK_EQ(dis(h, u"o.p++"),
           std::string("GetName o\nDup\nGetProp p\nToNumber\nDup\nInsert 2\nInc\nSetProp p\nPop\n"
                       "SetCompletion\nEnd\n"));
}

TEST(web_js_compile_a_template_converts_each_substitution_with_tostring) {
  Heap h;
  CHECK_EQ(dis(h, u"`a${x}b`"),
           std::string("Const \"a\"\nGetName x\nToStringOp\nAdd\nConst \"b\"\nAdd\nSetCompletion\nEnd\n"));
}

TEST(web_js_compile_a_regexp_literal_is_refused_by_name_until_the_satellite) {
  Heap h;
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, u"var r = /a/g;", CompileMode::Program, in, err) == nullptr);
  CHECK(err.message.find(u"satellite") != std::u16string::npos);
}

TEST(web_js_compile_hoists_vars_but_not_lets_and_not_inner_functions_vars) {
  Heap h;
  Interrupt in;
  CompileError err;
  Chunk* c = Compiler::compile(h, u"var a; { var b; let c; } function f(){ var d; }",
                               CompileMode::Program, in, err);
  REQUIRE(c != nullptr);
  const FunctionTemplate& prog = c->gabarits[0];
  REQUIRE_EQ(prog.vars.size(), size_t(2));
  CHECK(prog.vars[0]->view() == u"a");
  CHECK(prog.vars[1]->view() == u"b");
  REQUIRE_EQ(prog.fonctions.size(), size_t(1));
}

TEST(web_js_compile_a_hundred_thousand_term_concatenation_without_recursing) {
  // L'épine gauche que l'analyseur produit par une boucle : le compilateur la
  // descend par une boucle aussi. EN DEBUG, une descente récursive meurt ici.
  Heap h;
  std::u16string src = u"a";
  for (int i = 0; i < 100000; ++i) src += u"+a";
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, src, CompileMode::Program, in, err) != nullptr);
}

TEST(web_js_compile_a_break_out_of_a_let_block_pops_its_scope) {
  Heap h;
  const std::string d = dis(h, u"while (x) { let y = 1; break; }");
  // UN PushBlockScope, et le break émet son PopScope AVANT le Jump de sortie.
  const size_t push = d.find("PushBlockScope");
  const size_t pop = d.find("PopScope", push);
  const size_t saut = d.find("Jump ", pop);
  CHECK(push != std::string::npos);
  CHECK(pop != std::string::npos);
  CHECK(saut != std::string::npos);
}

TEST(web_js_compile_reports_a_syntax_error_with_its_line) {
  Heap h;
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, u"var a = 1;\nvar = 2;", CompileMode::Program, in, err) == nullptr);
  CHECK_EQ(err.line, 2u);
  CHECK(!err.message.empty());
}
```

- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : `CellKind::Chunk`** dans `value.hpp`, puis **constater que `heap.cpp` ne compile
  plus** (les deux `switch` exhaustifs exigent leur branche) — **c'est la preuve que le garde
  mord ; la noter au rapport.** Écrire les branches (`delete static_cast<Chunk*>(c)` ; tracer
  `constantes`, `gabarits[i].nom/parametres/vars`), `Heap::new_chunk()`, puis `opcode.hpp`,
  `chunk.hpp/.cpp`, `compiler.hpp/.cpp`. Le `Chunk` **charge** ses vecteurs comme `Obj` (tâche 2).
- [ ] **Step 4 : Release ET Debug, tout vert.**
- [ ] **Step 5 : discrimination.** (a) Remplacer `kOpInfo[]` par `std::array<OpInfo, kCount>` et
  retirer une ligne : **ça compile** — c'est la démonstration que la forme retenue est la seule qui
  morde ; la consigner, puis rétablir et constater que retirer une ligne **ne compile plus** ;
  (b) compiler `Binary` récursivement : le cas des cent mille termes tue le processus en Debug ;
  (c) émettre `Add` sans `ToStringOp` : le cas du gabarit rougit.
- [ ] **Step 6 : noms** (`disassemble_for_tests`, `line_of`, `op_length`, `compile`) et
  `python3 tools/hermeticite.py --module web/js` → rc=0.
- [ ] **Step 7 : commit.**

```bash
git add src/web/js tests/test_web_js.cpp
git commit -m "feat(js): le compilateur vers bytecode, et une table d'opcodes dont le garde mord

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 7 : la machine — trames, appels, coercition qui pousse une trame, point de sûreté

**C'est la tâche la plus porteuse de la phase.** Trois endroits y sont donnés **en entier**, parce
qu'une erreur n'y plante pas : elle **rejoue** ou **perd** un effet de bord en silence — le point
de sûreté, l'appel et le retour, et la reprise d'une instruction interrompue en pleine coercition.

**Files :**
- Create : `src/web/js/frame.hpp`, `src/web/js/vm.hpp`, `src/web/js/vm.cpp`
- Modify : `src/web/js/value.hpp` (`CellKind::Fun`), `src/web/js/object.hpp/.cpp` (`Fun`,
  `Value::function`), `src/web/js/heap.hpp/.cpp` (`new_function`, branches `Fun`), `js.hpp`
- Test : `tests/test_web_js.cpp`, `tests/test_web_js_vm.cpp`

**Deux précisions de la spec, posées ici :**
- **La `Vm` crée son objet global et ses intrinsèques** (prototypes d'`Object`, de `Function`,
  d'`Array`, et les sept prototypes d'erreur, **vides** en phase A — la phase B les remplit). Le §9
  écrivait `Vm(Heap&, Obj* global)` ; la phase C lira `vm.global()` pour y poser `document`.
- **Un portage du §9.4 en mécanique** : quand une instruction doit exécuter du JavaScript, elle
  rembobine `pc` sur son premier octet, note son **étape** dans la trame, pousse l'appelé et rend
  `Step::Pushed`. L'appelé rendra sa valeur **dans le registre `recu` de la trame appelante**, et
  l'instruction, réexécutée, reprend à son étape. Une valeur déjà convertie est **réécrite en place
  dans sa case de pile** : elle est enracinée par la pile, que le marqueur trace.

**Interfaces :**

```cpp
// dans src/web/js/object.hpp -- TÂCHE 7
enum class FunForm : uint8_t {
  Script,        // gabarit d'un Chunk + chaîne de portée
  // Intrinsic (eval) arrive à la tâche 8 ; Native, Bound, ForeignMethod en
  // phases B et C -- chacune AVEC son producteur.
};

class Chunk;
class Env;

class Fun final : public Obj {
 public:
  [[nodiscard]] FunForm form() const { return form_; }
  [[nodiscard]] Chunk* chunk() const { return chunk_; }
  [[nodiscard]] uint32_t gabarit() const { return gabarit_; }
  [[nodiscard]] Env* scope() const { return scope_; }
  // FLÉCHÉE : `this` LEXICAL, capturé à la création (Closure).
  [[nodiscard]] const Value& lexical_this() const { return this_lexical_; }

 private:
  friend class Heap;
  Fun(Obj* proto, Chunk* c, uint32_t g, Env* scope, Value this_lex)
      : Obj(CellKind::Fun, proto), form_(FunForm::Script), chunk_(c), gabarit_(g),
        scope_(scope), this_lexical_(this_lex) {}
  FunForm form_;
  Chunk* chunk_;
  uint32_t gabarit_;
  Env* scope_;
  Value this_lexical_;
};

// Dans Value (value.hpp), à côté de string/object :
//   static Value function(Fun* f);   -- défini dans object.cpp, où Fun est complet.

// Dans Heap (heap.hpp), PUBLIC -- la PREMIÈRE des quatre fabriques de Fun du
// §10 de la spec ; new_native, new_bound et new_foreign_method arrivent avec
// leurs producteurs (phases B et C). `portee` est un Env* (précision du
// 6 septembre au §5.4), pas un Obj*.
//   [[nodiscard]] Fun* new_function(Obj* prototype, Chunk* c, uint32_t gabarit,
//                                   Env* portee, Value this_lexical);
```

```cpp
// src/web/js/frame.hpp
#pragma once
#include <cstdint>
#include "web/js/value.hpp"

namespace sshos::web::js {

class Chunk;
class Env;
class Fun;

// OÙ VA LA VALEUR QUE CETTE TRAME RENDRA.
enum class RetourVers : uint8_t {
  Pile,        // appel ordinaire : écrite dans la case `dest` de l'appelant, sp = dest + 1,
               // et l'appelant CONTINUE après son Call
  Construit,   // `new` : idem, mais si la valeur n'est pas un objet, c'est `this` qui est rendu
  Recu,        // appel INTERNE d'une instruction (accesseur, valueOf/toString) : écrite dans
               // `recu` de l'appelant, qui RÉEXÉCUTE son instruction à son étape (§9.4)
  Fin,         // la trame du programme : rend la complétion
};

struct Frame {
  Chunk* chunk = nullptr;
  uint32_t pc = 0;
  Env* env = nullptr;
  Value this_v;
  Fun* callee = nullptr;          // nullptr pour la trame du programme
  uint32_t dest = 0;              // pour RetourVers::Pile/Construit : case de l'appelant
  RetourVers retour = RetourVers::Pile;
  // L'ÉTAT DE L'INSTRUCTION EN COURS (§9.4) : 0 = pas commencée. Remis à 0
  // quand l'instruction se termine. `recu` reçoit la valeur d'un appel interne.
  uint32_t etape = 0;
  Value recu;
  Value completion;               // SetCompletion / End
  uint32_t base_pile = 0;         // la pile de cette trame commence ici
  uint32_t base_gestionnaires = 0;// tâche 9
  Env* env_variables = nullptr;   // le maillon où vont les `var` d'un eval direct (tâche 8)
};

}  // namespace sshos::web::js
```

```cpp
// src/web/js/vm.hpp
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "web/engine/interrupt.hpp"
#include "web/js/chunk.hpp"
#include "web/js/frame.hpp"
#include "web/js/heap.hpp"

namespace sshos::web::js {

enum class Step : uint8_t { Next, Pushed, Returned, Threw, Interrupted, Aborted };

enum class AbortCause : uint8_t { None, Steps, Heap };

// CE QU'UN APPEL REND, ET CE QU'eval() REND. ⚠️ UN NATIF NE REND JAMAIS UN
// Step : Step est le vocabulaire de la BOUCLE, Completion celui d'un appel.
struct Completion {
  enum class Kind : uint8_t { Normal, Throw, Interrupted, Abort };
  Kind kind = Kind::Normal;
  Value value;                    // la valeur, ou l'exception si Throw
  AbortCause cause = AbortCause::None;
};

enum class ErrorKind : uint8_t { Error, TypeError, RangeError, SyntaxError, ReferenceError,
                                 EvalError, URIError, kCount };

// LES PROTOTYPES INTRINSÈQUES -- VIDES EN PHASE A, remplis par la phase B.
// Ils existent dès maintenant pour que la FORME des chaînes de prototypes
// soit juste : un objet littéral hérite d'Object.prototype dès la tâche 7.
struct Intrinsics {
  Obj* object_proto = nullptr;
  Obj* function_proto = nullptr;
  Obj* array_proto = nullptr;
  std::array<Obj*, static_cast<size_t>(ErrorKind::kCount)> error_proto{};
};

class Vm final : public RootSource {
 public:
  // ⚠️ NON MESURÉES (§16.1).
  static constexpr size_t kMaxStack = 64u * 1024u;               // cases
  static constexpr size_t kMaxSteps = 200u * 1000u * 1000u;      // par SCRIPT

  explicit Vm(Heap& h);       // crée le global et les intrinsèques ; s'enregistre comme RootSource
  ~Vm() override;             // ⚠️ se DÉSINSCRIT du tas -- qui peut être celui d'une FENÊTRE
  Vm(const Vm&) = delete;
  Vm& operator=(const Vm&) = delete;

  // Compile et exécute un programme. Un script coupé par `in` rend
  // Kind::Interrupted et RESTE EN VOL : resume() le reprend à l'instruction
  // EXACTE, sans rien recompiler ni rejouer.
  [[nodiscard]] Completion eval(std::u16string_view source, Interrupt& in);
  [[nodiscard]] Completion resume(Interrupt& in);
  [[nodiscard]] bool in_flight() const { return !trames_.empty(); }
  void abandon();                                    // vide trames et pile

  [[nodiscard]] Obj* global() const { return global_; }
  [[nodiscard]] const Intrinsics& intrinsics() const { return intr_; }
  [[nodiscard]] Heap& heap() const { return heap_; }

  // Une erreur JS NOMMÉE : un PlainObj de prototype error_proto[k], avec
  // `message` propre. `name` vit sur le prototype (posé à la construction).
  [[nodiscard]] Value make_error(ErrorKind k, std::u16string_view message);

  void trace_roots(Tracer& t) override;

  [[nodiscard]] size_t safepoints_for_tests() const { return safepoints_; }
  void set_max_steps_for_tests(size_t n) { max_steps_ = n; }

 private:
  [[nodiscard]] Step dispatch(Interrupt& in);
  [[nodiscard]] Step executer(Op op);                // le switch EXHAUSTIF
  // ⚠️ PRIVÉE : `grep -rn "push_frame" src/` -> vm.cpp SEUL (§9.5).
  [[nodiscard]] bool push_frame(Fun* f, Value this_v, uint32_t argv, uint32_t argc,
                                RetourVers retour, uint32_t dest);
  [[nodiscard]] Step op_return();                    // l'autre moitié du §9.4
  [[nodiscard]] Step lever(ErrorKind k, std::u16string_view message);   // pose exception_, rend Threw
  // ToPrimitive de la case `slot` (§9.4), avec indication de type : rend Next
  // quand la case contient une primitive, Pushed quand un valueOf/toString est
  // en vol, Threw sur TypeError.
  [[nodiscard]] Step to_primitive(uint32_t slot, bool hint_string);

  Heap& heap_;
  Obj* global_ = nullptr;
  Env* env_global_ = nullptr;
  Intrinsics intr_;
  // ⚠️ TAILLE FIXE, JAMAIS UN std::vector (§9.1) : les natifs recevront des
  // `const Value* argv` POINTANT DANS CETTE PILE, et un push_back qui réalloue
  // les ferait pendre.
  std::unique_ptr<Value[]> pile_;
  uint32_t sp_ = 0;
  std::vector<Frame> trames_;
  Value exception_;
  bool exception_en_vol_ = false;
  size_t steps_ = 0, max_steps_ = kMaxSteps, safepoints_ = 0;
  Chunk* programme_ = nullptr;     // le Chunk en cours, enraciné
};

}  // namespace sshos::web::js
```

**Le code qui porte un piège, en entier :**

```cpp
// LE POINT DE SÛRETÉ -- LE SEUL DE L'EXÉCUTION (§9.2).
Step Vm::dispatch(Interrupt& in) {
  Heap::Execution ex(heap_);       // collect_when_idle() refuse pendant ce temps
  for (;;) {
    in.poll();
    ++safepoints_;
    if (heap_.pressure()) heap_.collect_garbage();   // AVANT le test d'arrêt : un
    if (in.stopped()) return Step::Interrupted;      // script coupé laisse un tas propre
    if (++steps_ > max_steps_) return Step::Aborted;
    Frame& f = trames_.back();
    const uint32_t pc_instr = f.pc;
    const Op op = static_cast<Op>(f.chunk->code[f.pc]);
    f.pc += static_cast<uint32_t>(op_length(op));
    const Step st = executer(op);
    switch (st) {
      case Step::Next:
        trames_.back().etape = 0;   // ⚠️ trames_.back() : `f` peut avoir été poussée/dépilée
        break;
      case Step::Pushed:
        // L'instruction qui a poussé RÉEXÉCUTERA : rembobiner la trame APPELANTE
        // (l'avant-dernière désormais) sur le premier octet de l'instruction.
        trames_[trames_.size() - 2].pc = pc_instr;
        break;
      case Step::Returned:
        if (trames_.empty()) return Step::Returned;  // la trame Fin est partie
        break;
      case Step::Threw:
        // Tâche 9 : chercher un gestionnaire. En tâche 7 : pas de try, donc on rend.
        return Step::Threw;
      case Step::Interrupted:
      case Step::Aborted:
        trames_.back().pc = pc_instr;   // reprendre ICI
        return st;
    }
  }
}
```

⚠️ **`Frame& f` devient pendante dès que `executer` pousse une trame** (le `std::vector<Frame>`
peut réallouer). D'où `trames_.back()` relu après coup — une référence tenue à travers un appel
qui pousse est le défaut classique de ce code.

⚠️ **Rembobiner sur `Interrupted` n'arrive jamais au milieu d'une instruction** : `executer` ne
consulte pas `in`. Le rembobinage ne sert que pour `Pushed`. On le garde sur `Aborted`/`Interrupted`
par prudence : `resume()` doit reprendre à une frontière d'instruction **connue**.

```cpp
// L'APPEL. `argv` est l'indice de la PREMIÈRE case d'argument dans la pile.
bool Vm::push_frame(Fun* f, Value this_v, uint32_t argv, uint32_t argc, RetourVers retour,
                    uint32_t dest) {
  if (trames_.size() >= kMaxStack / 2 || sp_ + 64 >= kMaxStack) return false;  // -> RangeError
  const FunctionTemplate& g = f->chunk()->gabarits[f->gabarit()];
  Env* env = heap_.new_env(EnvKind::Declarative, nullptr, f->scope());
  if (env == nullptr) return false;          // -> Abort(Heap), décidé par l'appelant
  // LA REMONTÉE (ES5.1 §10.5), dans CET ORDRE : paramètres, puis fonctions,
  // puis var -- un `var` homonyme d'un paramètre ne l'écrase PAS.
  for (size_t i = 0; i < g.parametres.size(); ++i) {
    const Value v = i < argc ? pile_[argv + i] : Value::undefined();
    // ... poser la liaison (kWritable | kEnumerable, NON configurable) ;
    //     un paramètre en double : le DERNIER gagne (non strict)
  }
  // ... fonctions (Closure de chaque gabarit de g.fonctions), puis vars absentes -> undefined
  Frame nf;
  nf.chunk = f->chunk();
  nf.pc = g.entree;
  nf.env = env;
  nf.this_v = (g.flags & kFunArrow) ? f->lexical_this()
            : (this_v.is_nullish() ? Value::object(global_) : this_v);   // non strict, §5.3
  nf.callee = f;
  nf.retour = retour;
  nf.dest = dest;
  nf.base_pile = sp_;
  nf.env_variables = env;
  trames_.push_back(nf);
  return true;
}
```

```cpp
// LE RETOUR (opcode Return) -- l'autre moitié du §9.4.
Step Vm::op_return() {
  const Value v = pile_[--sp_];
  Frame fini = trames_.back();
  trames_.pop_back();
  sp_ = fini.base_pile;
  switch (fini.retour) {
    case RetourVers::Pile:
      pile_[fini.dest] = v;
      sp_ = fini.dest + 1;
      return Step::Returned;
    case RetourVers::Construit:
      pile_[fini.dest] = v.is_object() ? v : fini.this_v;
      sp_ = fini.dest + 1;
      return Step::Returned;
    case RetourVers::Recu:
      // L'appelant RÉEXÉCUTE son instruction (son pc a été rembobiné quand il a
      // poussé) ; il lit `recu` à son étape.
      trames_.back().recu = v;
      return Step::Returned;
    case RetourVers::Fin:
      trames_.back().completion = v;   // n'arrive pas : la trame Fin sort par End
      return Step::Returned;
  }
  return Step::Returned;
}
```

⚠️ **Dans `executer`, `Return` rend `Step::Returned`, et la boucle ne remet PAS `etape` à 0** :
l'appelant réexécute son instruction avec son étape **intacte**. C'est le seul cas où l'étape
survit à un passage dans la boucle, et la raison du `case Step::Returned: break;` sans
`etape = 0`.

```cpp
// ToPrimitive DE LA CASE `slot` (ES5.1 §8.12.8 et §9.1), ÉCRITE EN PLACE.
// Étapes : 0 = rien d'essayé ; 1 = premier essai (valueOf, ou toString si
// hint_string) en vol ; 2 = second essai en vol.
// ⚠️ UNE INSTRUCTION QUI CONVERTIT DEUX OPÉRANDES (Add, Lt…) CODE L'ÉTAPE PAR
// OPÉRANDE : étapes 0-2 pour le premier, 3-5 pour le second -- c'est ce qui
// garantit l'ordre de la SOURCE (D.2 m26) et qu'une conversion déjà faite
// n'est jamais rejouée.
Step Vm::to_primitive(uint32_t slot, bool hint_string) {
  Frame& f = trames_.back();
  if (!pile_[slot].is_object()) return Step::Next;
  const uint32_t locale = f.etape % 3;
  if (locale == 1 || locale == 2) {
    // RETOUR D'UN ESSAI : si c'est une primitive, l'écrire EN PLACE.
    if (!f.recu.is_object()) { pile_[slot] = f.recu; f.recu = Value(); return Step::Next; }
    if (locale == 2) return lever(ErrorKind::TypeError, u"conversion en primitive impossible");
  }
  // Prochain essai : valueOf puis toString (ou l'inverse si hint_string).
  const bool premier = (locale == 0);
  const char16_t* nom = (premier != hint_string) ? u"valueOf" : u"toString";
  // ... chercher `nom` sur l'objet (chaîne de prototypes) ; si appelable :
  //       f.etape = (f.etape - locale) + (premier ? 1 : 2);
  //       push_frame(fn, pile_[slot], sp_, 0, RetourVers::Recu, 0) ; return Step::Pushed;
  //     sinon : passer à l'essai suivant sans appel (locale 0 -> 1 -> 2), et au-delà
  //       lever TypeError.
  return Step::Next;
}
```

⚠️ **L'appel interne ne doit rien laisser sur la pile de l'appelant** : `push_frame(…, sp_, 0, …)`
avec zéro argument, et `op_return` remet `sp_` à `base_pile` de l'appelé, c'est-à-dire au `sp_`
d'avant. C'est ce qui rend vraie la règle « un gestionnaire qui peut rendre `Pushed` ne touche
pas `[0, sp_)` avant de s'être engagé » (§9.2).

**Ce que `executer` implémente à la tâche 7** : tout le tableau de la tâche 6 **sauf**
`TryBegin`/`TryEnd`/`PushCatchScope`/`Throw` (tâche 9 — à la tâche 7, `Throw` rend `Step::Threw`
sans gestionnaire), `PushWith`/`DeclLexical`/`InitLexical`/`CallEval` (tâche 8 — en attendant,
elles lèvent `SyntaxError « … arrive à la tâche 8 »`, **jamais** un `default:`). Le `switch` reste
**exhaustif**.

**Règles qui mordent :**
- `GetName` : remonter la chaîne d'`Env` ; maillon `Declarative` → `find_own` seul ; maillon
  `Global` → **avec** la chaîne de prototypes ; introuvable → `ReferenceError « x n'est pas
  défini »`.
- `GetProp`/`GetElem` sur une **primitive** (§6.2) : chaîne → `length` et indices en direct, et
  le reste sur `intr_.object_proto` (pas encore `String.prototype` : phase B) **sans
  matérialiser d'enveloppe**. Sur `undefined`/`null` → `TypeError « impossible de lire x de
  undefined »`.
- `Add` : ToPrimitive (défaut) des deux, **gauche puis droite** ; si l'un est une chaîne,
  concaténation (`Str::kMaxLength` dépassée → `RangeError`) ; sinon addition numérique.
- `Call` sur une non-fonction → `TypeError « x n'est pas une fonction »`.
- `push_frame` faux par profondeur → **`RangeError « pile d'exécution épuisée »`**, rattrapable
  (§19.1) ; faux par plafond du tas → `Abort(Heap)`.
- Une fabrique du tas qui rend `nullptr` **n'importe où** dans `executer` → `Step::Aborted` avec
  `AbortCause::Heap`. ⚠️ Jamais une cellule nulle posée dans une `Value`.

- [ ] **Step 1 : les cas.** Dans `tests/test_web_js.cpp`, **le cas d'ouverture du module, littéral
  du §18.5** :

```cpp
TEST(web_js_eval_adds_two_numbers_without_a_document) {
  Heap tas;
  Vm vm(tas);
  Interrupt in;
  const Completion c = vm.eval(u"1+2", in);
  CHECK(c.kind == Completion::Kind::Normal);
  CHECK(c.value.js_type() == Type::Number);
  CHECK_EQ(c.value.as_number(), 3.0);
}
```

  Et `tests/test_web_js_vm.cpp` :

```cpp
#include <cstdio>
#include <string>
#include "harness.hpp"
#include "web/engine/interrupt.hpp"
#include "web/js/js.hpp"

using namespace sshos::web;
using namespace sshos::web::js;

namespace {
// Évalue et rend la valeur en texte : nombres, chaînes, booléens, et le NOM
// de l'erreur si l'évaluation lève (lu en données, sans appeler de JS).
std::string ev(Vm& vm, std::u16string_view src) {
  Interrupt in;
  const Completion c = vm.eval(src, in);
  auto texte = [](const Value& v) -> std::string {
    switch (v.js_type()) {
      case Type::Undefined: return "undefined";
      case Type::Null: return "null";
      case Type::Bool: return v.as_bool() ? "true" : "false";
      case Type::Number: {
        char b[64]; std::snprintf(b, sizeof b, "%.17g", v.as_number()); return b;
      }
      case Type::String: { std::string s; for (char16_t u : v.as_str()->view()) s += char(u); return s; }
      case Type::Object: return "[object]";
      case Type::Function: return "[function]";
    }
    return "?";
  };
  switch (c.kind) {
    case Completion::Kind::Normal: return texte(c.value);
    case Completion::Kind::Throw: return "THROW";
    case Completion::Kind::Interrupted: return "INTERRUPTED";
    case Completion::Kind::Abort: return "ABORT";
  }
  return "?";
}
}  // namespace

TEST(web_js_vm_runs_closures_and_recursion) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function fib(n){ return n < 2 ? n : fib(n-1) + fib(n-2) } fib(20)"),
           std::string("6765"));
  CHECK_EQ(ev(vm, u"function mk(){ var c = 0; return function(){ return ++c } }"
                  u" var f = mk(); f(); f(); f()"), std::string("3"));
}

TEST(web_js_vm_binds_this_for_a_method_call_and_global_for_a_plain_call) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = { n: 7, m: function(){ return this.n } }; o.m()"), std::string("7"));
  CHECK_EQ(ev(vm, u"var n = 9; function g(){ return this.n } g()"), std::string("9"));
}

TEST(web_js_vm_constructs_with_new_and_a_prototype) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function P(x){ this.x = x } P.prototype.dbl = function(){ return this.x*2 };"
                  u" new P(21).dbl()"), std::string("42"));
}

TEST(web_js_vm_concatenates_when_either_side_is_a_string) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"1 + '2'"), std::string("12"));
  CHECK_EQ(ev(vm, u"'a' + 1 + 2"), std::string("a12"));
  CHECK_EQ(ev(vm, u"1 + 2 + 'a'"), std::string("3a"));
}

TEST(web_js_vm_coerces_left_then_right_in_source_order) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = ''; var a = { valueOf: function(){ log += 'A'; return 1 } };"
                  u" var b = { valueOf: function(){ log += 'B'; return 2 } };"
                  u" a + b; a > b; a <= b; log"), std::string("ABABAB"));   // D.2 m26
}

TEST(web_js_vm_calls_a_getter_from_an_object_literal) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = { get x(){ return 5 } }; o.x + 1"), std::string("6"));
}

TEST(web_js_vm_names_a_reference_error_and_typeof_does_not_throw) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"inconnu + 1"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"typeof inconnu"), std::string("undefined"));
}

TEST(web_js_vm_a_deep_recursion_is_a_range_error_not_a_crash) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(){ return f() } f()"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"1+1"), std::string("2"));       // la machine est réutilisable après
}

// REVIEW FOCUS N° 5 : la boucle infinie, Interrupted reprenable puis Aborted.
TEST(web_js_vm_an_infinite_loop_is_interruptible_then_aborted_by_its_budget) {
  Heap h;
  Vm vm(h);
  vm.set_max_steps_for_tests(1000000);
  int appels = 0;
  Interrupt in([&] { return ++appels == 3; });
  Completion c = vm.eval(u"while (true) {}", in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  CHECK(vm.in_flight());
  Interrupt in2;
  c = vm.resume(in2);
  CHECK(c.kind == Completion::Kind::Abort);
  CHECK(c.cause == AbortCause::Steps);
}

// REVIEW FOCUS N° 2 : un arrêt au milieu d'une instruction qui a DÉJÀ exécuté
// du JavaScript (une coercition) -- l'effet de bord n'est ni perdu ni rejoué.
TEST(web_js_vm_an_interrupted_instruction_replays_from_its_first_byte) {
  // Chaque tour fait UNE coercition (valueOf, qui incrémente n) au milieu
  // d'un Add. Un arrêt tombe souvent PENDANT le corps de valueOf, c'est-à-dire
  // pendant que l'Add de l'appelant attend son retour. Après reprises
  // successives, n doit valoir EXACTEMENT le nombre de tours : moins, une
  // conversion a été perdue ; plus, elle a été rejouée.
  const std::u16string src =
      u"var n = 0; var a = { valueOf: function(){ n++; return 10 } };"
      u" var x = 0; for (var i = 0; i < 1000; i++) x = a + 1; n";
  Heap h;
  Vm vm(h);
  int k = 0;
  auto source = [&] { return (++k % 3) == 0; };   // un arrêt toutes les ~3 consultations
  Interrupt in(source);
  Completion c = vm.eval(src, in);
  int reprises = 0;
  while (c.kind == Completion::Kind::Interrupted) {
    ++reprises;
    Interrupt suite(source);
    c = vm.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK(reprises > 0);                       // l'arrêt a bien eu lieu
  CHECK_EQ(c.value.as_number(), 1000.0);     // ni perdu (999) ni rejoué (1001 et plus)
}

TEST(web_js_vm_runs_its_campaign_under_gc_torture) {
  // REVIEW FOCUS N° 4 : la collecte à CHAQUE instruction, pendant les appels,
  // les coercitions et les accesseurs en vol. L'assertion EST le rapport ASan.
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function fib(n){ return n < 2 ? n : fib(n-1) + fib(n-2) } fib(12)"),
           std::string("144"));
  CHECK_EQ(ev(vm, u"var a = { valueOf: function(){ return {}.x || 3 } }; a + 'z'"),
           std::string("3z"));
  CHECK_EQ(ev(vm, u"var o = { get g(){ return [1,2,3] } }; o.g.length"), std::string("3"));
  CHECK_EQ(ev(vm, u"var s = ''; for (var i = 0; i < 50; i++) s = s + i; s.length"),
           std::string("90"));
  CHECK(h.collections_for_tests() > 100);
}
```

- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : `CellKind::Fun`**, constater que `heap.cpp` ne compile plus, écrire ses branches
  (tracer `chunk_`, `scope_`, `this_lexical_`, plus la partie `Obj`) ; puis `frame.hpp`, `vm.hpp`,
  `vm.cpp`. `Vm::trace_roots` trace : `pile_[0, sp_)`, **chaque** trame (`chunk`, `env`,
  `env_variables`, `this_v`, `callee`, `recu`, `completion`), `exception_`, `global_`,
  `env_global_`, les intrinsèques, `programme_`.
- [ ] **Step 4 : Release ET Debug.** Le cas de torture **doit** passer sous ASan sans rapport.
- [ ] **Step 5 : discrimination.** (a) Ne pas rembobiner sur `Pushed` : le cas du getter et celui
  de la coercition rougissent ; (b) remettre `etape = 0` sur `Returned` : la coercition se rejoue
  (`n` > 1000) ; (c) ne pas tracer `recu` : le cas de torture fait crier ASan ; (d) coercer la
  droite avant la gauche : `ABABAB` devient `BABA…` ; (e) remplacer `pile_` par un
  `std::vector<Value>` avec `push_back` : **le dire**, aucun cas de la phase A ne le discrimine
  (les natifs qui tiennent `argv` arrivent en phase B) — la garde est **déclarée** au rapport, et
  la phase B écrira le cas.
- [ ] **Step 6 : vérifications.**

```
grep -rn "push_frame" src/                         # -> vm.cpp seul
grep -rn "\.collect_garbage()" src/web/            # -> 1 ligne : dispatch()
python3 tools/hermeticite.py --module web/js       # rc=0
```

- [ ] **Step 7 : commit.**

```bash
git add src/web/js tests/test_web_js.cpp tests/test_web_js_vm.cpp
git commit -m "feat(js): la machine a pile, l'appel qui pousse une trame et la reprise a l'instruction exacte

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 8 : les portées — trois natures de maillon, `with`, `let`/`const`, `eval` direct, `arguments` lié

**Files :**
- Modify : `src/web/js/vm.hpp/.cpp`, `src/web/js/object.hpp/.cpp` (`Args`, `FunForm::Intrinsic`),
  `src/web/js/value.hpp` (`CellKind::Args`), `src/web/js/heap.hpp/.cpp`, `src/web/js/opcode.hpp`
  (`RenewBlockScope`), `src/web/js/compiler.cpp`
- Test : `tests/test_web_js_vm.cpp`

**Interfaces — ajoutées :**

```cpp
// object.hpp
enum class FunForm : uint8_t { Script, Intrinsic };
enum class IntrinsicId : uint8_t { Eval };   // Function, call, apply : phase B (§12.1)

// L'OBJET `arguments` LIÉ (ES5.1 §10.6, non strict ; précision du 6 septembre
// au §20.2 de la spec). Un objet EXOTIQUE : GetProp/SetProp/DeleteProp le
// consultent EN PREMIER. Pour un indice i < mapped.size() dont le nom n'a pas
// été délié (delete, ou défini par defineProperty -- phase B), lire et écrire
// passent par la liaison `mapped[i]` du maillon `env` : `arguments[0] = 5`
// change `a`, et `a = 3` change `arguments[0]`. Le descripteur reste de
// DONNÉES, comme la norme l'exige.
class Args final : public Obj {
 public:
  [[nodiscard]] Env* env() const { return env_; }
  [[nodiscard]] const std::vector<Str*>& mapped() const { return mapped_; }
  void unmap(size_t i) { if (i < mapped_.size()) mapped_[i] = nullptr; }
 private:
  friend class Heap;
  Args(Obj* proto, Env* env) : Obj(CellKind::Args, proto), env_(env) {}
  Env* env_;
  std::vector<Str*> mapped_;   // nullptr = délié
};
```

Opcode neuf, ajouté **en fin** d'`Op` avant `kCount` et à `kOpInfo` (l'assertion de la tâche 6
refuse de compiler sans sa ligne) :

| Opcode | Opérandes | Pile | Sens |
|---|---|---|---|
| `RenewBlockScope` | — | → | remplace le maillon déclaratif courant par une **copie** : la liaison **par itération** de `for (let i…)` |

**Règles qui mordent :**

- **Recherche par nature (§5.4)** : `Declarative` → propriété **propre** seule ; `With` et
  `Global` → avec la chaîne de prototypes. `GetNameCall` résolu dans un maillon `With` pousse
  **l'objet** comme `this` (`with (o) { f() }` : `this === o`).
- **`delete x`** : liaison déclarative (`var`, paramètre, fonction) posée **non configurable** →
  rend `false`, la liaison survit ; propriété de l'objet d'un `with`, ou globale implicite → la
  supprime, rend `true`. ⚠️ **Sauf** une `var` déclarée **par un `eval`**, configurable (ES5.1
  §10.5 étape 2) : `eval("var z"); delete z` rend `true`.
- **`PushWith`** : `null`/`undefined` → `TypeError` ; une **primitive** → refus nommé « `with`
  sur une primitive arrive avec les enveloppes (phase B) » — **temporaire**, commenté
  `⚠️ RETIRÉ PAR LA PHASE B` sur place.
- **`let`/`const`** : `DeclLexical` en tête de bloc pose une liaison `kUninit` ; lire ou écrire
  avant `InitLexical` → `ReferenceError « x n'est pas initialisé »` ; écrire un `const` →
  `TypeError`.
- **`for (let i = …; …; …)`** : le compilateur émet `RenewBlockScope` **avant** la mise à jour de
  chaque tour — c'est ce qui donne à chaque fermeture créée dans le corps **sa** valeur de `i`, et
  c'est la raison même pour laquelle on écrit `let` dans une boucle.
- **Une déclaration de fonction dans un bloc** est remontée dans la fonction englobante (le
  comportement des navigateurs ; ES5.1 ne la permet pas) — un choix de compatibilité, **écrit en
  commentaire** dans le compilateur.
- **`eval`** : le constructeur de `Vm` pose une globale `eval`, un `Fun` de forme `Intrinsic`.
  `CallEval n` : si l'appelé **est** cet intrinsèque → **eval direct** : argument non-chaîne →
  rendu tel quel ; sinon `Compiler::compile(…, CompileMode::Eval, …)`, et une trame dont `env` est
  celui de l'appelant, `env_variables` celui de l'appelant, `this` celui de l'appelant, la valeur
  de complétion rendue comme résultat de l'appel. Sinon (eval appelé sous un autre nom, ou appelé
  par `Call`) → **eval indirect** : portée **globale**. Une erreur de compilation lève une
  `SyntaxError` **rattrapable**. ⚠️ **Le compilateur en mode `Eval` ne remonte pas les `var` dans
  le global** : il émet, en tête, la déclaration de chaque `var` dans `env_variables` (une trame
  d'eval porte ses `vars` comme un gabarit ; l'entrée de trame les pose là).
- **`arguments`** est construit à l'entrée d'une fonction **si et seulement si** son gabarit porte
  `kFunUsesArguments` **ou** `kFunHasDirectEval` (D.2 m30), et lié au nom `arguments` dans son
  maillon. Une **fléchée** n'en a jamais : son `arguments` se résout dans l'englobante.

- [ ] **Step 1 : les cas** (dans `tests/test_web_js_vm.cpp`) :

```cpp
// LES QUATRE DIVERGENCES DE C4 (§5.4 de la spec), un cas par ligne du tableau.
TEST(web_js_vm_a_declared_variable_survives_delete) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var x = 1; (delete x) + ',' + typeof x"), std::string("false,number"));
}

TEST(web_js_vm_an_outer_variable_named_tostring_is_not_shadowed_by_a_scope_prototype) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var toString = 42; function f(){ return function(){ return toString }() } f()"),
           std::string("42"));
}

TEST(web_js_vm_a_call_resolved_through_with_receives_the_object_as_this) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = { n: 'o', f: function(){ return this.n } }; var r; with (o) { r = f() } r"),
           std::string("o"));
}

TEST(web_js_vm_with_sees_inherited_properties) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function P(){} P.prototype.h = 9; var r; with (new P()) { r = h } r"),
           std::string("9"));
}

TEST(web_js_vm_direct_eval_declares_in_the_callers_scope_and_indirect_eval_globally) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(){ eval('var z = 5'); return z } f()"), std::string("5"));
  CHECK_EQ(ev(vm, u"typeof z"), std::string("undefined"));          // pas fuité au global
  CHECK_EQ(ev(vm, u"function g(){ var e = eval; e('var w = 6'); return typeof w } g()"),
           std::string("undefined"));                                // indirect : PAS local…
  CHECK_EQ(ev(vm, u"w"), std::string("6"));                          // …mais global
  CHECK_EQ(ev(vm, u"eval('1; 2; 3')"), std::string("3"));            // valeur de complétion
  CHECK_EQ(ev(vm, u"eval(42)"), std::string("42"));                  // non-chaîne : rendue telle quelle
  CHECK_EQ(ev(vm, u"var y = 1; eval('var y = 2'); delete y"), std::string("false"));
  CHECK_EQ(ev(vm, u"eval('var z2 = 1'); delete z2"), std::string("true"));   // §10.5 : configurable
}

TEST(web_js_vm_a_syntax_error_in_eval_is_catchable_later_and_throws_now) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"eval('var = ;')"), std::string("THROW"));
}

TEST(web_js_vm_arguments_is_joined_to_the_parameters) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(a){ arguments[0] = 5; return a } f(1)"), std::string("5"));
  CHECK_EQ(ev(vm, u"function g(a){ a = 3; return arguments[0] } g(1)"), std::string("3"));
  CHECK_EQ(ev(vm, u"function k(a){ return arguments.length } k(1, 2, 3)"), std::string("3"));
  CHECK_EQ(ev(vm, u"function m(a){ return eval('arguments[0]') } m(42)"), std::string("42"));  // D.2 m30
  CHECK_EQ(ev(vm, u"function o(){ return (() => arguments[0])() } o(7)"), std::string("7"));
}

TEST(web_js_vm_let_has_a_temporal_dead_zone_and_const_refuses_assignment) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"{ x; let x = 1 }"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"const c = 1; c = 2"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"let a = 1; { let a = 2 } a"), std::string("1"));
}

TEST(web_js_vm_a_for_let_gives_each_iteration_its_own_binding) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var fs = {}; for (let i = 0; i < 3; i++) fs[i] = function(){ return i };"
                  u" fs[0]() + fs[1]() + fs[2]()"), std::string("3"));
  CHECK_EQ(ev(vm, u"var gs = {}; for (var j = 0; j < 3; j++) gs[j] = function(){ return j };"
                  u" gs[0]() + gs[1]() + gs[2]()"), std::string("9"));   // `var` : UNE liaison
}

TEST(web_js_vm_an_arrow_keeps_the_this_of_its_creation) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = { n: 4, f: function(){ return (() => this.n)() } }; o.f()"),
           std::string("4"));
}
```

- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : implémenter** (`CellKind::Args` ⇒ les deux `switch` du tas rougissent d'abord :
  le noter ; `RenewBlockScope` ⇒ l'assertion de `kOpInfo` rougit tant que sa ligne manque : le
  noter).
- [ ] **Step 4 : Release ET Debug, plus le cas de torture de la tâche 7 étendu** à un `with`, un
  `eval` direct et une boucle `for (let …)` sous `set_gc_stress_for_tests(true)`.
- [ ] **Step 5 : discrimination.** (a) Donner `Object.prototype` aux maillons déclaratifs :
  `toString` rougit ; (b) `this = undefined` sous `with` : le cas du `with` rougit ; (c) ne pas
  émettre `RenewBlockScope` : `3` devient `9` ; (d) construire `arguments` seulement sur
  `kFunUsesArguments` : le cas `m(42)` lève.
- [ ] **Step 6 : vérifications** (noms neufs, `hermeticite.py`).
- [ ] **Step 7 : commit.**

```bash
git add src/web/js tests/test_web_js_vm.cpp
git commit -m "feat(js): les trois natures de maillon, with, let par iteration, eval direct, arguments lie

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 9 : les exceptions — `try`/`catch`/`finally`, et l'erreur lue sans appeler de JavaScript

**Files :**
- Modify : `src/web/js/vm.hpp/.cpp`, `src/web/js/compiler.cpp`
- Test : `tests/test_web_js_vm.cpp`

**Interfaces — ajoutées à `Vm` :**

```cpp
  // LE MESSAGE D'UNE EXCEPTION NON RATTRAPÉE, POUR LA RANGÉE DE DIAGNOSTIC
  // (§19.1 de la spec, D.2 m23). ⚠️ IL N'APPELLE JAMAIS DE JAVASCRIPT : il lit
  // `name` et `message` comme propriétés de DONNÉES (propres ou héritées) ; un
  // accesseur, ou une valeur qui n'est pas une chaîne, est remplacé par une
  // chaîne de repli. Appeler toString() ici serait la récursion C++ que la
  // décision 2 condamne, et un toString hostile pourrait boucler.
  [[nodiscard]] std::u16string describe_exception(const Value& exc) const;
```

```cpp
// PRIVÉ :
  struct Gestionnaire {
    uint32_t trame;      // indice dans trames_
    uint32_t sp;         // pile à restaurer
    uint32_t cible;      // pc du catch
    Env* env;            // maillon à restaurer -- TRACÉ
  };
  std::vector<Gestionnaire> gestionnaires_;
```

**Compilation de `finally` — par DUPLICATION, et pourquoi.** ES5.1 exige qu'un `finally` s'exécute
à **chaque** sortie du `try` : fin normale, `break`, `continue`, `return`, exception. Plutôt que
des « enregistrements de complétion » dans la machine, le compilateur **recopie le bloc `finally`**
à chaque sortie non exceptionnelle, et pose un gestionnaire « attrape-tout » qui exécute le
`finally` puis **relance**. Coût : du code dupliqué (borné par la taille du `finally` × le nombre de
sorties) ; gain : **aucun état neuf dans la machine**, et donc rien de neuf à tracer ni à
reprendre après une interruption.

- `try { A } catch (e) { B } finally { C }` →
  `TryBegin L1` ; `TryBegin L0` ; A ; `TryEnd` ; `Jump L2` ;
  `L0:` `PushCatchScope e` ; B ; `PopScope` ;
  `L2:` `TryEnd` ; C ; `Jump Lfin` ;
  `L1:` (exception sur la pile) C ; `Throw` ; `Lfin:`
- Une sortie par `return v` / `break` / `continue` **à travers** un `try` émet, dans l'ordre : pour
  chaque `try` traversé du plus intérieur au plus extérieur, `TryEnd` puis sa copie de `finally` ;
  puis les `PopScope` des maillons traversés ; puis le saut ou le `Return`. Pour `return v`, la
  valeur est calculée **avant** et reste sur la pile pendant les `finally` (chaque `finally` est
  compilé à pile équilibrée).
- Un `return` **dans** un `finally` l'emporte sur l'exception ou le `return` en cours : c'est ce
  que la duplication donne gratuitement, et c'est ce que la norme veut.

**Lever** : `Step::Threw` remonte à `dispatch`, qui cherche le gestionnaire le plus récent ; s'il
y en a un, il dépile les trames jusqu'à `trame`, restaure `sp` et `env`, pousse l'exception, met
`pc = cible`, et **continue** ; sinon il rend `Threw`. ⚠️ **Une trame `RetourVers::Recu` dépilée par
une exception n'écrit RIEN dans `recu`** : l'instruction appelante est abandonnée avec sa trame.

- [ ] **Step 1 : les cas.**

```cpp
TEST(web_js_vm_catches_what_it_throws_and_runs_finally_on_every_exit) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"try { throw 1 } catch (e) { e + 1 }"), std::string("2"));
  CHECK_EQ(ev(vm, u"var l = ''; try { l += 'a' } finally { l += 'b' } l"), std::string("ab"));
  CHECK_EQ(ev(vm, u"function f(){ try { return 'r' } finally { log = 'f' } } var log; f() + log"),
           std::string("rf"));
  CHECK_EQ(ev(vm, u"var n = 0; for (var i = 0; i < 3; i++) { try { if (i == 1) break } finally { n++ } } n"),
           std::string("2"));
  CHECK_EQ(ev(vm, u"function g(){ try { throw 1 } finally { return 'gagne' } } g()"),
           std::string("gagne"));          // un return dans finally l'emporte
}

TEST(web_js_vm_catches_its_own_type_errors_and_range_errors) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"try { undefined.x } catch (e) { 'attrape' }"), std::string("attrape"));
  CHECK_EQ(ev(vm, u"function f(){ return f() } try { f() } catch (e) { 'pile' }"), std::string("pile"));
  CHECK_EQ(ev(vm, u"try { inconnu } catch (e) { e.message.length > 0 }"), std::string("true"));
}

TEST(web_js_vm_an_exception_unwinds_through_a_pending_coercion) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = { valueOf: function(){ throw 'v' } };"
                  u" try { a + 1 } catch (e) { e }"), std::string("v"));
  CHECK_EQ(ev(vm, u"1 + 1"), std::string("2"));   // la pile et les trames sont propres après
}

TEST(web_js_vm_describes_an_uncaught_exception_without_calling_javascript) {
  Heap h;
  Vm vm(h);
  Interrupt in;
  Completion c = vm.eval(u"throw { name: 'X', message: 'm' }", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  CHECK(vm.describe_exception(c.value) == u"X: m");
  c = vm.eval(u"var calls = 0; throw { get message(){ calls++; return 'piege' } }", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  (void)vm.describe_exception(c.value);
  CHECK_EQ(ev(vm, u"calls"), std::string("0"));       // AUCUN accesseur appelé
  c = vm.eval(u"undefined.x", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  CHECK(vm.describe_exception(c.value).find(u"TypeError") == 0);
}
```

- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : implémenter** (`gestionnaires_` tracés dans `trace_roots` ; `TryEnd` dépile un
  gestionnaire ; `Throw` pose `exception_` et rend `Threw` ; `dispatch` traite `Threw`).
- [ ] **Step 4 : Release ET Debug ; et le cas de torture étendu** à un `try`/`finally` et à une
  exception levée **depuis** un `valueOf`.
- [ ] **Step 5 : discrimination.** (a) Ne pas copier `finally` sur `break` : `2` devient autre
  chose ; (b) écrire `recu` quand une trame `Recu` est dépilée par une exception : le cas de la
  coercition qui lève produit un état faux au tour suivant — le vérifier en remplaçant `1 + 1`
  par une seconde coercition ; (c) appeler le getter dans `describe_exception` : `calls` vaut 1.
- [ ] **Step 6 : la fin de phase — vérifications mécaniques complètes.**

```
python3 tools/couches.py --essai && python3 tools/couches.py --strict
python3 tools/hermeticite.py                                  # rc=0 : web/js mesuré, hermétique
ls build-release/CMakeFiles/sshos_core.dir/src/web/js/*.o | wc -l    # > 0
nm build-release/CMakeFiles/sshos_core.dir/src/web/js/*.o | grep _GLOBAL__sub_I_   # -> VIDE
grep -rn "push_frame" src/                                    # -> vm.cpp seul
grep -rn "\.collect_garbage()" src/web/                       # -> 1 ligne
grep -rn '#include "web/' src/web/js/ | grep -v 'web/js/\|web/engine/interrupt.hpp'   # -> RIEN
```

  Puis la **suite entière** en Release et sous ASan : 0 échec, 0 rapport. Consigner au rapport le
  nombre de cas avant/après la phase.

- [ ] **Step 7 : commit.**

```bash
git add src/web/js tests/test_web_js_vm.cpp
git commit -m "feat(js): try catch finally par duplication, et l'erreur decrite sans appeler de JavaScript

Fin de la phase A : eval execute le coeur d'ES5.1 sans arbre, sans reseau,
sans processus, et les deux outils de couches le prouvent.

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

## Fin de la phase A — ce qui est vrai, et ce qui ne l'est pas encore

**Vrai** : `eval` exécute le cœur d'ES5.1 sans arbre ; la machine est interruptible et reprenable
à l'instruction exacte ; la collecte tient sous torture ; `web/js` est hermétique **et c'est
mesuré** par deux outils qui ont été rouges avant d'être verts.

**Pas encore** : aucune intégrée (`[].push`, `"a".toUpperCase()`, `Object.keys` lèvent
« n'est pas une fonction ») ; aucun littéral `/…/` ; `with` sur une primitive refusé. Trois refus
**temporaires et nommés**, chacun commenté sur place avec la tâche qui le retire.

**La phase B s'écrit maintenant**, contre les interfaces que celle-ci a **réellement** livrées.
