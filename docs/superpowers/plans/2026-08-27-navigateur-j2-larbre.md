# Navigateur — jalon 2 « L'arbre » — plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Un fichier `.html` local s'ouvre dans le Navigateur et **se lit** — titres, paragraphes, listes, `blockquote`, `pre`, emphase — et ses liens se suivent au clic.

**Architecture :** Quatre modules neufs sous `src/web/`. `web/text` convertit des octets en UTF-8. `web/html` tokenise en **rendant la main** (jamais en appelant) et bâtit un arbre. `web/dom` est une arène à poignées dont **`Mutation` est la porte d'écriture unique** — la même que celle qu'empruntera JavaScript au J3. `web/paint` transforme DOM + largeur en une **liste d'affichage** conservée après la peinture, que `text_in_range()` et `source_at()` lisent à la place de la grille.

**Tech Stack :** C++20, **zéro dépendance externe**, glibc/Linux. Cadre de test maison (`TEST`, `CHECK`, `CHECK_EQ`). CMake ; `src/*.cpp` est en `GLOB_RECURSE`, donc **aucun module neuf n'exige de toucher `CMakeLists.txt`**.

**Spec :** `docs/superpowers/specs/2026-08-23-jalon-2-navigateur-design.md` (2 126 lignes, 20 sections).
**Spec maîtresse :** `docs/superpowers/specs/2026-08-21-navigateur-design.md` (§5 carte des modules, §9 grappes de graphèmes, §12 pipeline, §13 feuille de route, §15 vérification).
**Socle :** jalon 1 livré, `main` à `dc186ff`, **1 579 cas au vert** en Release et sous ASan/UBSan.

---

## Global Constraints

Ces règles lient **toutes** les tâches. Les exigences de chaque tâche les incluent implicitement.

- **Le namespace C++ est `sshos`** alors que le projet s'appelle `termos`. **Délibéré. Ne jamais « corriger ».**
- **Zéro dépendance externe.** Pas de gtest, pas de fmt, pas de ncurses, pas de bibliothèque HTML. C++20, glibc/Linux.
- **Ne jamais modifier `CMakeLists.txt`.** `src/*.cpp` est en `GLOB_RECURSE` : les modules neufs sont pris automatiquement. Les tests sont en glob **non récursif** sur `tests/test_*.cpp` — donc **à plat dans `tests/`**, jamais dans un sous-répertoire.
- **Un seul fil, un seul epoll, aucun mutex** dans le moteur.
- **Le moteur a le droit de bloquer** (§3.3 du maître). La suspension du tokeniseur n'est **pas** un budget de trame : c'est la **réentrance** de l'analyseur.
- **Commentaires et documentation en français accentué** ; **messages de commit en français sans accents**. `\033`, jamais `\e`.
- **`[[nodiscard]]`** sur toute fonction dont ignorer le retour est un défaut.
- **Discipline de l'orpheline déclarée.** Toute méthode livrée sans appelant de production porte **sur place** un commentaire nommant son futur appelant **et exigeant le retrait de ce commentaire** quand l'appelant arrive. Ce défaut est apparu **vingt-quatre fois** sur ce projet ; une fois, `InputParser::timeout()` n'était jamais purgé et `vim` était inutilisable avec 732 tests au vert.
- **Règle de discrimination, non négociable :** *chaque garde ajoutée a un test qui échoue sans elle*, vérifié en **retirant réellement la garde** et en observant l'échec. Une garde qu'aucun test ne discrimine se **déclare telle** dans le rapport de tâche, jamais couverte par un test complaisant.
- **Règle de couches**, vérifiée par `python3 tools/couches.py --strict` :

  ```
  web/text     ->  (rien de web/)
  web/url      ->  (rien de web/)
  web/dom      ->  web/url SEUL
  web/engine/{interrupt,halt}  ->  (rien)          <- deux feuilles
  web/html     ->  web/dom, web/text, {interrupt.hpp, halt.hpp}
  web/paint    ->  web/dom, {interrupt.hpp, halt.hpp}, render
  web/loader   ->  web/url, web/text, {interrupt.hpp}
  web/engine   ->  web/{text,dom,html,paint,loader,url,wire}
  web/renderer ->  tout web/
  apps/browser ->  web/wire + web/url SEULS        <- jamais le moteur (T12)
  ```

  - **R-C1** — `web/dom`, `web/html` et `web/paint` n'incluent de `web/engine` que **`interrupt.hpp` et `halt.hpp`**, jamais `page.hpp`. `page.hpp` inclut `web/wire/wire.hpp` (`page.hpp:11`) : l'inclure depuis `web/dom` traînerait le protocole du fil dans l'arbre.
  - **R-C2** — aucun type de `web/engine` n'apparaît dans une signature de `web/dom` ni de `web/paint`.
- 🔴 **Jamais de commande détachée** (`&`, `nohup`, `disown`). Trois implémenteurs l'ont fait au jalon 1 ; l'un a laissé `src/` muté en pleine campagne et produit un échec indiscernable d'un vrai défaut. Travail long : **premier plan**, redirigé vers un fichier.
- **`/var/tmp`, jamais `/tmp`** — `/tmp` est un tmpfs de 2,7 Go déjà rempli une fois par une compilation d'essai.
- **Sécurité des sondes :** relever le pid du bureau par `~/.local/bin/termos --status` — **le LANCEUR, jamais `~/.local/libexec/termos`**, qui répond « aucun demon » alors que le bureau tourne (seul le lanceur pose `TERMOS_BOOT_ID=bureau01`). Vérifier le **même pid** après. **Quatre sondes ont déjà tué la session de travail de l'utilisateur.**
- **Restaurer un fichier muté** avec `copyfile` + `os.utime` explicite, **jamais `shutil.copy2`** : il préserve la mtime, `make` relie sans recompiler et garde le mutant en silence.
- **Chercher dans la grille rejouée** (`sonde.grid_has()`), jamais dans le flux brut : une trame positionne le curseur et n'a aucun retour à la ligne.
- **Aucun compte de tests n'est écrit nulle part** dans le code, les scripts ou la CI. Le critère est « zéro échec ». **Recompter, jamais citer.**

---

## Arborescence livrée

Chaque fichier a **une** responsabilité. Aucun n'existe aujourd'hui.

| Fichier | Responsabilité |
|---|---|
| `src/web/engine/halt.hpp` | `enum class Halt { Done, Stopped }` — en-tête **feuille**, n'inclut rien |
| `src/web/text/decoder.{hpp,cpp}` | Octets → UTF-8. UTF-8, windows-1252, BOM, `decide()`, redémarrage d'encodage |
| `src/web/dom/node.hpp` | `NodeId{index,gen}`, `NodeKind`, `Attr`, `SourceSpan` |
| `src/web/dom/write_outcome.hpp` | `WriteOutcome` — en-tête **feuille** (§4.2 : évite l'arête `web/dom → web/html`) |
| `src/web/dom/document.{hpp,cpp}` | L'arène, la marque monotone. **Aucune méthode publique non-const** |
| `src/web/dom/mutation.{hpp,cpp}` | **LA PORTE UNIQUE** d'écriture. Seul `friend` de `Document` |
| `src/web/dom/host.{hpp,cpp}` | `HostValue`, `HostStatus`, `HostObject`, `DomHost` |
| `src/web/html/input_stream.{hpp,cpp}` | Tampon plat, **pile** de points d'insertion, compaction |
| `src/web/html/entities.hpp` | 2 231 références nommées, `inline constexpr`, dichotomie |
| `src/web/html/tokenizer.{hpp,cpp}` | Les **77** états, `ContentMode`, `Yield` |
| `src/web/html/tree_builder.{hpp,cpp}` | Jeu d'éléments courant, six règles de récupération |
| `src/web/html/parser.{hpp,cpp}` | `HtmlParser` : `pump` / `resume_after_script` / `document_write` |
| `src/web/paint/display_list.hpp` | `Segment`, `RowLine`, `Block`, `DisplayList` |
| `src/web/paint/reading_mode.{hpp,cpp}` | `ReadingModeBuilder` : DOM + largeur → liste d'affichage |
| `src/web/engine/make_page.{hpp,cpp}` | **Le lecteur de `resp.mime`** — le point de branchement |
| `src/web/engine/html_page.{hpp,cpp}` | `HtmlPage` : boucle d'analyse, peinture, liens |
| `tools/atteignabilite.py` | L'outil que le §15.2 du maître appelle « l'outil qui manque » |

**Fichiers existants modifiés, et rien d'autre :**

| Fichier | Modification |
|---|---|
| `src/web/engine/page.hpp` | `layout()` rend `Halt` ; les quatre commentaires « au J4 » corrigés |
| `src/web/engine/page.cpp` | `PlainTextPage::layout()` rend `Halt` |
| `src/web/renderer/renderer.cpp` | Ligne **442** : `st.needs_layout = (h != Halt::Done)` ; `apply_response()` appelle `make_page()` ; `<title>` réel ; clic `a[href]` |
| `src/web/loader/loader.cpp` | Écrit `Response::charset` |
| `tools/couches.py` | Les onze arêtes du §4.3, la table d'en-têtes par arête, `--essai` fabrique une violation de R-C1 |
| `tests/test_web_page.cpp` | Les 37 sites deviennent des assertions sur `Halt` |

---

## Les treize tâches

L'ordre vient du §17 de la spec : **squelette vertical puis épaisseur**. La tâche 2 traverse toute la pile dans sa version la plus mince, et **tous les appelants de production existent dès la tâche 2** — chaque module ultérieur atterrit dans un chemin d'appel qui tourne déjà.

| # | Tâche | Ce qu'on voit à la fin |
|---|---|---|
| 0 | Les deux filets | `atteignabilite.py` et les onze arêtes de `couches.py` existent **avant** le premier fichier neuf |
| 1 | `Halt` et la reprise | Une mise en page interrompue **reprend** |
| 2 | **Le squelette vertical** | `file:///…/p.html` **affiche ses paragraphes**. `resp.mime` a un lecteur |
| 3 | `web/text` complet | Une page windows-1252 se lit |
| 4 | `InputStream` complet + O1/O2/O3 | Le théorème de stabilité tient sous compaction **et** sous insertion |
| 5 | Le tokeniseur complet | Flux identique quel que soit le découpage ; `kFeedSlice` **mesuré** |
| 6 | `TreeBuilder` complet | Un document mal formé produit un arbre |
| 7 | La marque monotone | Un défilement ne rebâtit **rien** ; une largeur changée rebâtit **tout** |
| 8 | Le mode lecture complet | **La page se LIT** |
| 9 | `<script>` | Une page à `<script>` suspend, reprend, et le dit à l'écran |
| 10 | Le protocole d'objet hôte | Les quatre coutures **composent** |
| 11 | La navigation | **On navigue** dans des pages locales, à la souris |
| 12 | Mutation, inventaire, bilan | Le jalon complet |

---

## Décisions transverses — elles lient les treize corps

Cinq questions se posent dans **plus d'une** tâche, et chacune a été tranchée une fois, ici,
plutôt que treize fois en silence. Les corps qui suivent les appliquent sans les rediscuter ;
une tâche qui s'en écarterait serait un défaut, pas une variante.

### 1. La forme d'assertion : `CHECK(a == b)`, jamais `CHECK_EQ`, sur onze types

**`CHECK_EQ` ne compile pas** sur `Halt`, `NodeKind`, `TokState`, `Yield`, `ParseStatus`,
`TreeBuilder::Action`, `WriteOutcome`, `HostStatus`, `text::Encoding`, `dom::NodeId`,
`dom::SourceSpan` — ni sur un `std::pair` ni sur un `std::optional`. Le `show()` générique du
harnais fait `os << v` (`tests/harness.hpp:100-105`) et `CHECK_EQ` l'appelle sur **les deux**
opérandes, inconditionnellement (`:153-162`). Un `enum class` n'a pas d'`operator<<`, et
`grep operator<< tests/harness.hpp` ne rend **rien**.

Deux issues existaient. **Celle qui est retenue est `CHECK(a == b)`**, pour trois raisons, et
la troisième est décisive :

1. **Une spécialisation `show<T>` a exactement un appelant : le chemin d'échec de `CHECK_EQ`.**
   C'est de la surface livrée sans appelant de production — le défaut signature de ce projet,
   apparu **vingt-quatre fois**. `CHECK(a == b)` n'ajoute rien.
2. Le harnais devrait alors **inclure `web/`**. Il n'inclut aujourd'hui que `render/cell.hpp`,
   pour `show<sshos::Color>` — un type de la couche de base, présent dans `Grid` et lu par une
   dizaine de fichiers. Faire descendre `web/dom/node.hpp`, `web/html/tokenizer.hpp`,
   `web/html/parser.hpp`, `web/dom/host.hpp`, `web/engine/halt.hpp` et `web/text/encoding.hpp`
   dans un en-tête que **tous** les fichiers de test incluent — y compris ceux qui ne parlent
   ni de web ni de HTML — est un couplage qu'aucun de ces fichiers ne demande.
3. **Ce serait onze spécialisations réparties sur sept tâches.** `Halt` naît à la tâche 1,
   `NodeId`/`SourceSpan`/`NodeKind`/`Encoding`/`ParseStatus`/`Yield`/`TokState`/`Action` à la 2,
   `WriteOutcome` à la 4, les 77 états à la 5, `HostStatus` à la 10. `tests/harness.hpp`
   deviendrait un **goulot d'étranglement sériel** que sept tâches sur treize modifient — et une
   spécialisation oubliée casserait la compilation de la suite entière, pas d'un fichier.

⚠️ **Le prix est payé et il est nommé : `CHECK(a == b)` n'imprime pas les deux valeurs.** Le
message d'échec porte le texte de l'expression, donc le nom de l'énumérateur attendu, et rien
de plus. C'est acceptable sur des types à deux à six valeurs dont le nom attendu est dans la
ligne ; ça ne le serait pas sur un entier, et **`CHECK_EQ` reste la forme par défaut partout
ailleurs** — sur les `size_t`, les `uint32_t`, les `std::string`, les `std::string_view`, et sur
les membres `.begin` / `.end` d'une `SourceSpan`, qui sont des `size_t`.

⚠️ **Et la troisième convention est écartée.** Une rédaction employait
`CHECK_EQ(static_cast<int>(a), static_cast<int>(b))` : ça compile, ça imprime `obtenu = 0 /
attendu = 1`, et **ça ne nomme ni l'un ni l'autre**. Un numéro d'énumérateur dans un message
d'échec oblige à ouvrir l'en-tête pour lire le message. Retiré partout.

Deux conséquences mécaniques, à tenir :

- **`dom::SourceSpan` porte `bool operator==(const SourceSpan&) const = default;`** (tâche 2).
  Sans lui, `_a == _b` ne compile pas non plus — le §8.1 de la spec l'omet, et le contrat
  d'interface de la tâche 2 l'omettait aussi alors que son corps l'écrivait.
- **`dom::NodeId` porte déjà le sien** (§8.1, `= default`).

### 2. Le constructeur d'`HtmlPage`, une seule signature

Trois rédactions en portaient trois. La forme définitive, contre laquelle les tâches 7, 8 et 11
s'écrivent :

```cpp
HtmlPage(std::string source, std::string_view charset_label, Url base);
```

- **Tâche 2** livre la forme à deux paramètres, `HtmlPage(std::string source, Url base)`, et le
  déclare : `Encoding` n'a qu'une valeur et `encoding_from_label()` n'existe pas encore, donc un
  paramètre `charset` y serait de la surface morte.
- **Tâche 3** **insère le paramètre du milieu**, avec `decide()` qui le lit. `make_page()` gagne
  une ligne, et **ce changement d'une ligne EST la preuve de l'appelant**.
- `source` et `base` **par valeur** : les deux sont déplacés dans des membres, et
  `Document(Url base)` prend déjà la base par valeur — une `const Url&` forcerait une copie de
  plus à chaque page. `charset_label` en `string_view` : il n'est que recopié dans un membre.

⚠️ **Il n'existe pas de `Document::set_base_url_at_construction()`.** Une rédaction l'appelait ;
aucune tâche ne la produit, et elle **casserait la promesse absolue du §8.2** — « AUCUNE MÉTHODE
PUBLIQUE NON-const, SANS AUCUNE EXCEPTION », qui s'est déjà cassée une fois sur le papier. La
base passe par `explicit Document(Url base)` (tâche 2), dans la liste d'initialisation.

### 3. Les quatre symboles que personne ne produisait — et qui les produit

Quatre types ou fonctions étaient **nommés par plusieurs tâches et écrits par aucune**. Chacun a
désormais **un** producteur, et il est **antérieur** à tous ses consommateurs.

| Symbole | Produit par | Premier consommateur | Pourquoi là |
|---|---|---|---|
| `TreeBuilder::revalidate_open_elements()` (+ `open_elements_for_tests()`, `Mutation::alive()`) | **tâche 6** | `HtmlParser::resume_after_script()`, tâche 9 | La tâche 6 possède `open_` et ses invariants. La tâche 2 la renvoyait à la 3, la 3 la refuse **avec raison** (`restart_with()` bâtit un analyseur neuf, pile vide), la 9 l'appelle : le cercle laissait `resume_after_script()` **non compilable**. §7.4, §8.4, §15.1 n° 8 |
| `src/web/dom/write_outcome.hpp` et `dom::WriteOutcome` | **tâche 4** | `InputStream::write_at_insertion_point()`, même tâche | Aucune liste de fichiers ne le créait. Il naît avec son premier consommateur, sous `web/dom` et **jamais** sous `web/html` : `DomHost::WriteHook` le nommera (tâche 10), et `web/dom → web/html` est l'arête interdite que ce `std::function` existe pour éviter (§4.2, §19) |
| `HtmlParser::tree_builder()` | **tâche 3** | `HtmlPage::maybe_restart_encoding()`, même tâche | La tâche 2 la renvoyait à la 3, dont le **Produit** ne la portait pas et dont le `git add` ne touchait pas `parser.hpp`. Un accesseur d'une ligne, jamais orphelin |
| `Document::force_quirks()` **et le 5ᵉ paramètre de `Mutation::create_doctype()`** | **tâche 6** | l'accesseur est vérifié sans être lu ; son lecteur de production est le mode quirks, **J4** | §15.1 n° 11 : « `Document` DOIT exposer leurs accesseurs, sinon c'est de la mémoire en écriture seule — un défaut pire qu'une méthode sans appelant ». Aucun verbe de la porte ne pouvait l'écrire : ni les cinq parties **ni la spec §8.3** ne donnaient ce paramètre à `create_doctype()`. Un seul site d'appel : `TreeBuilder::on(const DoctypeToken&)` |

### 4. Les trois types qui grandissent, et le garde qui l'impose

Trois énumérations et un variant naissent **réduits** à la tâche 2 et grandissent ensuite. C'est
la doctrine du dépôt — un énumérateur sans producteur est le défaut signature au format
énumération, celui qui a fait couper `Yield::Suspended` et `HostStatus::NotCallable` (§15.2) —
et **aucune tâche ne doit nommer une valeur avant la tâche qui la produit** : avec un
`ParseStatus` à trois valeurs, `s == ParseStatus::AwaitingScript` est **une erreur de
compilation**, pas une branche morte.

| Type | Tâche 2 | Puis | Le garde |
|---|---|---|---|
| `html::Token` | 4 alternatives — `StartTag`, `EndTag`, `Character`, `Eof` | **tâche 5** ajoute `DoctypeToken` et `CommentToken` | Chaque `std::visit` exhaustif cesse de compiler : `TreeBuilder::accept()` (tâche 6) et `oracles::flatten()` (tâche 5, étape 1a bis) |
| `TreeBuilder::Action` | `{ Continue, Stop }` | **tâche 6** ajoute `SwitchTokenizer`, **tâche 9** ajoute `RunScript` | `-Wswitch -Werror` chez `HtmlParser::pump()` |
| `html::ParseStatus` | `{ Done, NeedInput, Interrupted }` | **tâche 9** ajoute `AwaitingScript` | `-Wswitch -Werror` chez `HtmlPage::layout()` **et** chez `une_passe()` de `tests/test_web_html_bench.cpp` |
| `text::Encoding` | `{ Utf8 }` | **tâche 3** ajoute `Windows1252` | `-Wswitch -Werror`, plus les cas de `web_text_` |

⚠️ **Un garde de compilateur ne couvre pas les `if`.** Quatre **helpers de test** interrogent
`ParseStatus` par comparaison et non par `switch` : `parse_to_tree()` et le `found()` de
`web_html_tree_discovers_a_meta_charset` (tâche 6), `Lu::Lu()` (tâche 8), et le fuzz de la
tâche 5. Ils sont écrits **sans** `AwaitingScript`, et **la tâche 9 les reprend nommément** —
sinon ils tournent en boucle sur la première fixture à `<script>` et c'est le superviseur de
délai qui le dit. La liste est dans le corps de la tâche 9.

⚠️ **`oracles::Flat::kind` est un énumérateur nommé, jamais `Token::index()`.** L'index de
`CharacterToken` passe de 2 à 4 entre la tâche 4 et la tâche 5 : un cas qui comparerait un
index changerait de sens sans changer d'une ligne, et aucun compilateur ne le dirait.

### 5. Ce qu'une tâche a le droit de consommer

**Une tâche ne consomme que ce qu'une tâche ANTÉRIEURE produit.** Chaque bloc **Consomme** ci-
dessous nomme la tâche d'origine, et cette attribution a été recontrôlée une par une contre les
blocs **Produit** qui la précèdent. Trois familles de renvois croisés ont été corrigées :
`revalidate_open_elements()` (2→3, 3 refuse, 6→2, 9→6, personne ne l'écrivait),
`dom::WriteOutcome` (2→4 et 4→2), et les cinq membres que la tâche 8 réclamait à la tâche 7
alors que le **Produit** de la tâche 7 s'arrêtait avant eux (`Block::built_at_first`,
`DisplayList::resize_owners()`, `::block_at()`, `::note_rebuilt()`, `::reindex()`).

⚠️ **Et deux règles de duplication, parce que les couches l'imposent.** `is_heading()` et
`kScanChunk` sont **recopiés** dans `web/paint/reading_mode.cpp` depuis
`web/html/tree_builder.cpp` et `web/engine/page.cpp` : les originaux vivent dans des espaces de
noms **anonymes**, donc invisibles d'une autre unité de traduction, et les exporter créerait
`web/paint → web/html` (arête interdite, §4.3) et une violation de R-C1. Trois lignes recopiées
contre une arête que `couches.py` rejette : la copie gagne, et elle porte le nom de sa jumelle.
À l'inverse, **la règle « charset, sinon http-equiv+content » n'est écrite qu'une fois**, dans
`web/text/sniff.cpp` : c'est pour ce second appelant que `text::encoding_of_meta()` prend un
accesseur en `std::function`, et `TreeBuilder::note_encoding()` (tâche 6) l'**appelle** au lieu
de la réécrire.

---

## Tâche 0 : Les deux filets, avant le premier fichier neuf

**Contexte.** Le J2 ajoute **quatre** modules sous `src/web/` et déclare **treize** orphelines.
La condition de report de `tools/atteignabilite.py` — « en attendant un second satellite de
`src/web/`, `balayage.py` + `couches.py` suffisent tant qu'il n'y en a qu'un »
(`docs/REPRISE-NAVIGATEUR.md:291`) — tombe, et elle tombe largement. Sans lui, treize
orphelines déclarées n'ont pour filet que treize paragraphes : c'est exactement l'état qui a
caché vingt-quatre défauts. Les deux outils existent donc **avant** le premier fichier neuf,
et **aucun des deux n'est cru avant d'avoir été éprouvé contre une réponse connue.**

**Fichiers :**
- Créer : `tools/atteignabilite.py`
- Modifier : `tools/couches.py:31-49` (le jeu `INTERDIT`), `tools/couches.py:53-60` (une table
  neuve `EN_TETES` juste après `EXEMPTE`), `tools/couches.py:81-108` (`scan()`),
  `tools/couches.py:111-121` (`refus()` et `exemptees()`), `tools/couches.py:124-153`
  (`essai()`), `tools/couches.py:180-185` (l'affichage de `main()`)
- Test : **aucun cas C++.** Les épreuves sont `couches.py --essai` et
  `atteignabilite.py --essai` ; elles vivent DANS les outils, comme au J1, et elles sont
  rouges à l'étape 2 puis vertes à l'étape 4. Rien sous `tests/` ne bouge.

**Interfaces :**
- Consomme :
  - `couche(chemin_relatif) -> str` (`tools/couches.py:63`) — **inchangée**, elle dérive déjà
    `web/text`, `web/dom`, `web/html`, `web/paint` mécaniquement (`"web/" + parts[1]`).
  - `EXEMPTE: dict[(str, str), str]` (`tools/couches.py:53`) — inchangée, une seule entrée,
    `("web/renderer", "daemon")`.
  - Les cibles CMake `termos` (`CMakeLists.txt:23`, `add_executable(termos src/main.cpp)`) et
    la bibliothèque `sshos_core` (`CMakeLists.txt:20`, `GLOB_RECURSE` sur `src/*.cpp`).
  - `git archive HEAD`, `cmake`, `c++filt`, `nm`, un éditeur de liens qui comprend
    `--print-gc-sections` (vérifié : `/usr/bin/x86_64-linux-gnu-ld.bfd`).
- Produit :
  - `tools/couches.py` :
    - `EN_TETES: dict[tuple[str, str], set[str]]` — la table d'en-têtes autorisés PAR ARÊTE.
    - `scan(racine) -> tuple[list[tuple[str, str, str, str]], int]` — **quatre** champs par
      arête désormais : `(fichier, couche_de, couche_vers, include)`. Le quatrième est neuf,
      et c'est lui qui rend R-C1 vérifiable.
    - `refus(aretes) -> list[tuple[str, str, str, str, str]]` —
      `(fichier, de, vers, include, pourquoi)`, `pourquoi` valant `"arete interdite"` ou
      `"en-tete hors table (R-C1)"`.
    - `exemptees(aretes) -> list[tuple[str, str, str, str]]`.
    - `essai() -> int` — **deux** témoins positifs et **trois** témoins négatifs.
  - `tools/atteignabilite.py` :
    - `analyse(racine, travail, cible) -> dict[str, tuple[list[str], set[str]]]` — par objet
      de `src/web/`, `(fonctions jetées démanglées, fonctions définies)`.
    - `rapport(res) -> int` — imprime, rend le nombre de fonctions jetées.
    - `essai(racine, travail, cible) -> int` — l'épreuve contre le retrait connu.
    - CLI : `--racine`, `--cible` (défaut `termos`), `--travail` (défaut
      `/var/tmp/atteignabilite`), `--strict`, `--essai`.

---

- [ ] **Étape 1 : écrire le test qui échoue**

**1a — la nouvelle épreuve de `couches.py`, et le brancardage qui la rend exécutable.**

L'épreuve d'aujourd'hui fabrique une arête `web/js → web/dom` et vérifie qu'elle ressort. Elle
ne peut rien dire de R-C1, qui n'est pas une affaire de *paire de couches* mais d'*en-tête* :
`web/dom → web/engine` est **légitime** pour `interrupt.hpp` et `halt.hpp`, et **interdite**
pour `page.hpp`. Un jeu de paires ne sait pas exprimer ça.

Le brancardage — faire porter l'include par chaque arête — n'est pas la règle, mais l'épreuve
ne peut pas s'écrire sans lui. Il s'écrit donc ici, **la table `EN_TETES` restant VIDE** :
c'est ce vide-là qui produit le rouge.

```python
# Juste après EXEMPTE (tools/couches.py:60). VIDE À CETTE ÉTAPE : c'est ce
# qui rend l'épreuve de R-C1 rouge, et une épreuve qui ne peut pas être
# rouge ne certifie rien.
EN_TETES = {}
```

```python
def scan(racine):
    """Toutes les arêtes (fichier, couche_source, couche_incluse, include)
    que portent les `#include "..."` de src/, source et destination
    différentes.

    ⚠️ LE QUATRIÈME CHAMP EST NEUF (jalon 2, tâche 0), ET IL PORTE R-C1.
    Comparer des RÉPERTOIRES ne peut pas dire « web/dom a le droit d'inclure
    web/engine/interrupt.hpp et web/engine/halt.hpp, et RIEN D'AUTRE de
    web/engine » -- or c'est exactement la règle qui empêche page.hpp, et
    donc web/wire/wire.hpp qu'il inclut (page.hpp:11), de descendre dans
    l'arbre. Sans l'include, l'outil ne voit qu'une arête autorisée.

    Rend AUSSI le nombre de fichiers réellement lus : sans lui, main() ne
    peut pas distinguer « aucune arête interdite » de « je n'ai rien
    ouvert du tout » (voir sa garde de racine vide)."""
    src = os.path.join(racine, "src")
    aretes = []
    fichiers = 0
    for root, _, fs in os.walk(src):
        for f in sorted(fs):
            if not f.endswith((".cpp", ".hpp")):
                continue
            fichiers += 1
            p = os.path.join(root, f)
            rel = os.path.relpath(p, src).replace(os.sep, "/")
            c_de = couche(rel)
            for ligne in io.open(p, encoding="utf-8"):
                m = INCLUDE_RE.search(ligne)
                if not m:
                    continue
                c_vers = couche(m.group(1))
                if c_de != c_vers:
                    aretes.append((rel, c_de, c_vers, m.group(1)))
    return aretes, fichiers


def refus(aretes):
    """Parmi des arêtes (fichier, de, vers, include), celles qu'aucune
    EXEMPTE nommée ne couvre et qui violent SOIT le jeu de paires INTERDIT,
    SOIT la table d'en-têtes par arête EN_TETES (règle R-C1).

    L'ORDRE DES TROIS TESTS EST PORTEUR : une EXEMPTE nommée l'emporte sur
    tout -- c'est ce qui garde ("web/renderer", "daemon") lisible plutôt
    que silencieuse -- puis la paire, puis l'en-tête. Une arête absente des
    trois est LIBRE : la table ne restreint que ce qu'elle nomme, sinon
    chaque include de render/ ou common/ demanderait une entrée."""
    out = []
    for f, a, b, inc in aretes:
        if (a, b) in EXEMPTE:
            continue
        if (a, b) in INTERDIT:
            out.append((f, a, b, inc, "arete interdite"))
        elif (a, b) in EN_TETES and inc not in EN_TETES[(a, b)]:
            out.append((f, a, b, inc, "en-tete hors table (R-C1)"))
    return out


def exemptees(aretes):
    """Les arêtes qui violeraient INTERDIT si EXEMPTE ne les couvrait pas --
    affichées pour que l'exception reste visible, jamais silencieuse."""
    return [(f, a, b, inc) for f, a, b, inc in aretes if (a, b) in EXEMPTE]
```

Et dans `main()`, les deux boucles d'affichage suivent le quatrième champ :

```python
    v = refus(aretes)
    for f, c1, c2, inc, pourquoi in v:
        print("INTERDIT : %s (%s -> %s) via %s -- %s" % (f, c1, c2, inc, pourquoi))
    for f, c1, c2, inc in exemptees(aretes):
        print("EXEMPTE  : %s (%s -> %s) via %s -- %s" % (f, c1, c2, inc, EXEMPTE[(c1, c2)]))
```

**L'épreuve elle-même.** Elle gagne le cas R-C1 exigé par le §4.2 — un
`#include "web/engine/page.hpp"` dans un fichier de `web/dom` — et, surtout, **trois témoins
NÉGATIFS**. Sans eux, une table qui refuserait *tout* passerait l'épreuve : une épreuve qui
n'a que sa moitié positive ne distingue pas un outil juste d'un outil qui crie sur tout.

```python
def essai():
    """L'ÉPREUVE : fabrique EN MÉMOIRE des arêtes dont on connaît la réponse,
    sans jamais toucher au disque, et vérifie que refus() rend EXACTEMENT
    celles qu'il doit rendre.

    ⚠️ SON CODE DE SORTIE PORTE SUR LE SCRIPT, PAS SUR L'ARBRE, et il a
    fallu la revue finale du jalon 1 (I1 de la tranche 5) pour que la
    distinction soit lisible par une machine. Cette fonction rendait `1`
    DANS LES DEUX BRANCHES -- épreuve réussie et épreuve cassée -- au motif
    qu'« une violation délibérément fabriquée doit sortir non nul ».
    Convention désormais : 0 = l'épreuve a réussi, non nul = le script est
    cassé. Voir le §9 bis de docs/REPRISE.md, où balayage.py a menti de
    cette façon précise, deux fois.

    ⚠️ ET LES TROIS TÉMOINS NÉGATIFS SONT LA MOITIÉ NEUVE (jalon 2, tâche
    0). La table EN_TETES a un mode d'échec que le jeu de paires n'avait
    pas : REFUSER TROP. Une table vide côté valeurs -- {("web/dom",
    "web/engine"): set()} -- ferait ressortir les deux positifs et
    passerait une épreuve purement positive, tout en interdisant à
    web/dom d'inclure halt.hpp, c'est-à-dire en cassant le jalon entier
    dès sa tâche 2. Les négatifs sont ce qui distingue « la règle est
    écrite » de « la règle est écrite JUSTE »."""
    positifs = [
        # L'ancien, conservé : une paire d'INTERDIT.
        ("src/web/js/faux.cpp", "web/js", "web/dom", "web/dom/document.hpp"),
        # LE NEUF, ET C'EST EXACTEMENT R-C1 : page.hpp inclut web/wire/wire.hpp
        # (page.hpp:11) ; l'inclure depuis web/dom traînerait le protocole du
        # fil dans l'arbre, et web/engine reviendrait en sens inverse.
        ("src/web/dom/faux.cpp", "web/dom", "web/engine", "web/engine/page.hpp"),
    ]
    negatifs = [
        # LES DEUX FEUILLES DE web/engine, nommables depuis l'arbre.
        ("src/web/dom/vrai.cpp", "web/dom", "web/engine", "web/engine/interrupt.hpp"),
        ("src/web/dom/vrai.cpp", "web/dom", "web/engine", "web/engine/halt.hpp"),
        # LA SEULE ARÊTE SORTANTE DE web/dom : Document::base_url() rend un Url&.
        ("src/web/dom/vrai.cpp", "web/dom", "web/url", "web/url/url.hpp"),
    ]
    v = refus(positifs)
    if len(v) != len(positifs):
        print("ECHEC DE L'EPREUVE : %d violation(s) sur %d ressortent" % (len(v), len(positifs)))
        return 1
    faux = refus(negatifs)
    if faux:
        for f, a, b, inc, _p in faux:
            print("ECHEC DE L'EPREUVE : %s (%s -> %s) via %s refusee A TORT" % (f, a, b, inc))
        return 1
    for f, a, b, inc, pourquoi in v:
        print("ESSAI (arete fabriquee) : %s (%s -> %s) via %s -- trouvee, %s"
              % (f, a, b, inc, pourquoi))
    print("ESSAI (temoins negatifs) : %d arete(s) legitime(s) laissee(s) passer" % len(negatifs))
    print("=== l'epreuve reussit : l'arete interdite ressort ===")
    return 0
```

**1b — `tools/atteignabilite.py`, avec son épreuve entière et une `analyse()` MUETTE.**

Le fichier est créé complet **sauf son corps de mesure** : `analyse()` rend `{}`. C'est un
rouge mécanique et honnête — l'épreuve tourne jusqu'au bout et déclare que le retrait connu
n'est pas ressorti. Écrire l'épreuve après la mesure, c'est écrire une épreuve qu'on n'a
jamais vue échouer.

```python
#!/usr/bin/env python3
"""L'ATTEIGNABILITE PAR L'EDITEUR DE LIENS -- « l'outil qui manque » (§15.2
de la spec maitresse du navigateur).

balayage.py trouve les FONCTIONS sans appelant, par le texte. Il ne peut pas
trouver « le fichier brotli.cpp ENTIER n'est jamais atteint parce que
Content-Encoding: br n'est jamais demande ». A l'echelle d'un navigateur,
c'est ce second cas qui va se produire.

Le principe : compiler avec -ffunction-sections -fdata-sections, RELIER LES
OBJETS UN A UN (jamais l'archive : un membre d'archive que personne ne tire
n'entre pas dans le lien, ne produit donc AUCUNE section a jeter, donc
AUCUNE ligne a lire -- c'est-a-dire que le cas brotli.cpp, le seul que cet
outil existe pour trouver, disparaitrait en silence), puis demander a
l'editeur de liens ce qu'il a jete : -Wl,--gc-sections -Wl,--print-gc-sections.

    python3 tools/atteignabilite.py            # la liste
    python3 tools/atteignabilite.py --strict   # sort 1 si la liste n'est pas vide
    python3 tools/atteignabilite.py --essai    # L'EPREUVE, contre un retrait connu

⚠️ IL LIE `termos`, JAMAIS `termos_tests`. Lier le binaire de test garde tout
vivant : c'est precisement l'illusion qui a cache vingt-quatre defauts.
MESURE, PAS SUPPOSE (jalon 2, tache 0) : sur l'arbre ou le retrait connu est
applique, lier termos sort `sshos::web::Interrupt::reset()` -- et lier
termos_tests ne la sort PAS (tests/test_web_interrupt.cpp l'appelle deux
fois, l. 133 et 146) et sort a la place `sshos::web::run_renderer(int)`, qui
est le point d'entree de production du moteur. Le binaire de test rend donc,
sur le meme arbre, un FAUX NEGATIF et un FAUX POSITIF.

⚠️ IL LIT LE COMMIT, PAS LE REPERTOIRE DE TRAVAIL : --essai passe par
`git archive HEAD`. Une modification non commitee n'est PAS mesuree, et le
script ne peut pas s'en apercevoir. Commiter d'abord (c'est deja la regle de
portee des sauvegardes de mutation de ce projet).

ANGLES MORTS, a connaitre AVANT de croire une sortie vide :
  - LES VIRTUELLES. Une methode virtuelle est referencee par la vtable meme
    si personne ne l'appelle : les cinq virtuelles de HostObject (orpheline
    n° 4 du §15.1, la plus grosse du jalon) sont HORS DE PORTEE de cet
    outil. Leur filet est l'oracle O5, pas celui-ci, et le §15.3 de la spec
    du jalon 2 l'ecrit deja.
  - TOUT CE DONT ON PREND L'ADRESSE : une fonction rangee dans un
    std::function, une table de pointeurs, un callback -- atteinte du point
    de vue du lieur, jamais appelee du point de vue du programme.
  - `[[gnu::used]]`, `__attribute__((retain))`, les constructeurs globaux.
  - LTO : les sections disparaissent avant la passe de gc et la sortie
    devient muette. Ce script NE PASSE PAS -flto, et ne doit pas.
  - LES FONCTIONS EN LIGNE ET LES TEMPLATES. Definies dans un en-tete, elles
    atterrissent dans une section COMDAT (`.text.NOM[NOM]`) ou ne sont pas
    emises du tout. Le filtre les ecarte volontairement : ce ne sont pas des
    modules morts, et les compter noierait le signal. Ce que cet outil voit,
    ce sont les fonctions DEFINIES DANS UN .cpp. Corollaire a ne pas
    oublier : `PlainTextPage::layout_count_for_tests()` (page.hpp:135) et
    `Interrupt::polls_for_tests()` (interrupt.hpp:76) sont en ligne et
    n'ont aucun appelant de production -- cet outil ne les verra jamais.
  - LES DONNEES. Seules les sections `.text` sont lues ; une table constante
    que plus personne n'indexe ne ressort pas ici.
  - UN LIEUR QUI NE CONNAIT PAS --print-gc-sections (mold, lld selon les
    versions) se tait, et un silence a exactement la forme d'un succes.
    D'ou la garde « aucune ligne du tout -> rc=2 », soeur de la garde de
    racine vide de couches.py.
"""
import argparse
import io
import os
import re
import shutil
import subprocess
import sys

LIGNE = re.compile(r"removing unused section '([^']+)' in file '([^']+)'")

# GCC coupe les chemins froids dans des sections `.text.unlikely.NOM` : sans
# ce retrait, `unlikely._ZN5sshos3web12run_rendererEi` ne se demangle pas et
# ressort comme une SECONDE entree, mangle, a cote de la vraie. Mesure sur
# ce depot, pas suppose.
PREFIXES = ("unlikely.", "hot.", "startup.", "exit.")

# L'ANCRE DU RETRAIT CONNU. Interrupt::reset() est defini hors-ligne
# (interrupt.cpp:24), n'est pas virtuel, personne n'en prend l'adresse, et il
# a EXACTEMENT DEUX sites d'appel de production -- renderer.cpp:297 (branche
# Navigate) et renderer.cpp:435 (avant chaque layout). Verifie au commit
# 92988fa. Si le compte change, l'epreuve s'arrete et le DIT : une ancre qui
# a bouge sans qu'on le remarque est la facon exacte dont balayage.py a menti
# deux fois.
ANCRE_FICHIER = "src/web/renderer/renderer.cpp"
ANCRE_LIGNE = "interrupt_->reset();"
ANCRE_COMPTE = 2
ANCRE_SYMBOLE = "sshos::web::Interrupt::reset()"


def _run(cmd, cwd=None, capture_stderr=False):
    p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, text=True)
    if p.returncode != 0:
        sys.stderr.write(p.stdout)
        sys.stderr.write(p.stderr)
        raise RuntimeError("echec de : %s" % " ".join(cmd))
    return p.stderr if capture_stderr else p.stdout


def _compilateur(build):
    """Le MEME compilateur que celui du build de cote, relu dans le cache --
    jamais un `c++` en dur : le relien manuel doit voir la meme
    bibliotheque standard que la compilation."""
    for l in io.open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8"):
        if l.startswith("CMAKE_CXX_COMPILER:"):
            return l.split("=", 1)[1].strip()
    raise RuntimeError("CMAKE_CXX_COMPILER absent du cache de %s" % build)


def _demangle(noms):
    if not noms:
        return {}
    out = subprocess.run(["c++filt"], input="\n".join(noms), text=True,
                         stdout=subprocess.PIPE).stdout.splitlines()
    return dict(zip(noms, out))


def _objets(build, cible):
    out = []
    for d in ("sshos_core.dir", "%s.dir" % cible):
        for r, _, fs in os.walk(os.path.join(build, "CMakeFiles", d)):
            for f in fs:
                if f.endswith(".o"):
                    out.append(os.path.join(r, f))
    return sorted(out)


def _definies(obj):
    """Les fonctions `sshos::` DEFINIES et EXTERNES de cet objet ('T' pour
    nm). Sert au seul verdict que balayage.py ne peut pas rendre : jetees ==
    definies, c'est-a-dire MODULE ENTIER NON ATTEINT."""
    nm = shutil.which("nm") or "nm"
    txt = subprocess.run([nm, "--defined-only", obj], stdout=subprocess.PIPE,
                         text=True).stdout
    bruts = [l.split()[2] for l in txt.splitlines()
             if len(l.split()) == 3 and l.split()[1] == "T"]
    d = _demangle(bruts)
    return {d[b] for b in bruts if d[b].startswith("sshos::")}


def analyse(racine, travail, cible):
    return {}  # ÉTAPE 1 : MUETTE. La mesure arrive à l'étape 3.


def rapport(res):
    total = 0
    for rel in sorted(res):
        jetees, definies = res[rel]
        total += len(jetees)
        for j in jetees:
            print("JETEE : %s -- %s" % (j, rel))
        if definies and set(jetees) == definies:
            print("MODULE ENTIER NON ATTEINT : %s (%d/%d fonctions jetees)"
                  % (rel, len(jetees), len(definies)))
    print("=== %d fonction(s) de src/web/ jetee(s) par l'editeur de liens ===" % total)
    return total


def essai(racine, travail, cible):
    """L'EPREUVE, CONTRE UN RETRAIT CONNU. DEUX MESURES, PAS UNE : l'arbre
    TEMOIN ne doit PAS sortir l'ancre (elle y est appelee), l'arbre MUTANT
    doit la sortir (son seul appelant y a ete retire). Une epreuve qui n'a
    que sa moitie positive ne distingue pas un outil juste d'un outil qui
    crie sur tout -- et c'est le mode d'echec exact que le §15.2 du maitre
    reproche a balayage.py."""
    base = os.path.join(travail, "essai")
    shutil.rmtree(base, ignore_errors=True)
    temoin, mutant = os.path.join(base, "temoin"), os.path.join(base, "mutant")
    os.makedirs(temoin)
    tar = subprocess.run(["git", "-C", racine, "archive", "HEAD"],
                         stdout=subprocess.PIPE)
    subprocess.run(["tar", "x", "-C", temoin], input=tar.stdout, check=True)
    shutil.copytree(temoin, mutant)

    p = os.path.join(mutant, ANCRE_FICHIER)
    s = io.open(p, encoding="utf-8").read()
    n = s.count(ANCRE_LIGNE)
    if n != ANCRE_COMPTE:
        print("ECHEC DE L'EPREUVE : l'ancre a bouge -- %d occurrence(s) de "
              "« %s » dans %s, %d attendue(s)"
              % (n, ANCRE_LIGNE, ANCRE_FICHIER, ANCRE_COMPTE))
        return 1
    io.open(p, "w", encoding="utf-8").write(
        s.replace(ANCRE_LIGNE, "/* RETRAIT CONNU (--essai) */"))

    avant = analyse(temoin, os.path.join(base, "t"), cible)
    apres = analyse(mutant, os.path.join(base, "m"), cible)
    vu_avant = any(ANCRE_SYMBOLE in j for j, _ in avant.values())
    vu_apres = any(ANCRE_SYMBOLE in j for j, _ in apres.values())
    if vu_avant:
        print("ECHEC DE L'EPREUVE : %s ressort de l'arbre TEMOIN, ou elle est "
              "pourtant appelee -- faux positif" % ANCRE_SYMBOLE)
        return 1
    if not vu_apres:
        print("ECHEC DE L'EPREUVE : %s ne ressort PAS de l'arbre MUTANT, ou "
              "son seul appelant a ete retire -- faux negatif" % ANCRE_SYMBOLE)
        return 1
    print("ESSAI temoin  : %s absente, comme il se doit" % ANCRE_SYMBOLE)
    print("ESSAI mutant  : %s ressort, comme il se doit" % ANCRE_SYMBOLE)
    print("=== l'epreuve reussit : le retrait connu ressort, et lui seul ===")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--racine", default=".")
    ap.add_argument("--cible", default="termos",
                    help="JAMAIS termos_tests -- voir l'en-tete de ce fichier")
    ap.add_argument("--travail", default="/var/tmp/atteignabilite",
                    help="/var/tmp, JAMAIS /tmp (tmpfs de 2,7 Go)")
    ap.add_argument("--strict", action="store_true",
                    help="sort 1 si au moins une fonction de src/web/ est jetee")
    ap.add_argument("--essai", action="store_true",
                    help="eprouve l'outil contre un retrait connu, temoin compris")
    a = ap.parse_args()
    # /tmp EST UN TMPFS DE 2,7 Go, DEJA REMPLI UNE FOIS PAR UNE COMPILATION
    # D'ESSAI -- cmake avait alors annonce un compilateur casse. Le refus est
    # ici plutot que dans un commentaire : deux builds complets tiennent dans
    # ce script.
    if a.travail == "/tmp" or a.travail.startswith("/tmp/"):
        print("REFUS : /tmp est un tmpfs de 2,7 Go, deja rempli une fois par "
              "une compilation d'essai. Utiliser /var/tmp.")
        return 2
    os.makedirs(a.travail, exist_ok=True)
    try:
        if a.essai:
            return essai(os.path.abspath(a.racine), a.travail, a.cible)
        n = rapport(analyse(os.path.abspath(a.racine), a.travail, a.cible))
    except RuntimeError as e:
        print("RIEN N'A ETE MESURE : %s" % e)
        return 2
    return 1 if (a.strict and n) else 0


if __name__ == "__main__":
    sys.exit(main())
```

---

- [ ] **Étape 2 : le lancer et constater l'échec**

Lancer :

```bash
cd /home/storm/dev/termos
python3 tools/couches.py --essai ; echo "rc=$?"
python3 tools/atteignabilite.py --essai ; echo "rc=$?"
```

Attendu — **deux rouges, aux deux messages exacts ci-dessous** (relevés en exécutant
réellement les versions muettes) :

```
ECHEC DE L'EPREUVE : 1 violation(s) sur 2 ressortent
rc=1
```

La paire `web/js → web/dom` ressort ; la violation R-C1 **non**, parce que `EN_TETES` est
vide et que `refus()` n'a donc rien à comparer.

```
ECHEC DE L'EPREUVE : sshos::web::Interrupt::reset() ne ressort PAS de l'arbre MUTANT, ou son seul appelant a ete retire -- faux negatif
rc=1
```

⚠️ **Le second message est la moitié qui compte.** Il prouve que l'épreuve d'atteignabilité
**peut** échouer. Un outil de vérification dont on n'a jamais vu l'épreuve rouge ne vaut pas
plus que son silence — c'est mot pour mot ce qui est arrivé deux fois à `balayage.py`.

---

- [ ] **Étape 3 : l'implémentation minimale**

**3a — les onze arêtes du §4.3, la famille `daemon`, et la table d'en-têtes.**

À écrire juste après `INTERDIT.add(("apps/browser", "daemon"))` (`tools/couches.py:49`) :

```python
# LES ONZE ARETES DU JALON 2 (§4.3 de la spec du jalon). couches.py savait
# DEJA deriver web/text, web/dom, web/html et web/paint -- couche() rend
# "web/" + parts[1] pour n'importe quel chemin sous src/web/, et le dire
# autrement serait faux. Ce qui manquait, c'est qu'AUCUNE arete d'INTERDIT
# ne nommait ces modules : le jeu contenait exactement quatre paires.
INTERDIT |= {
    # web/text est une FEUILLE : elle transforme des octets en UTF-8 et ne
    # connait ni arbre, ni analyseur, ni protocole. Sa position dans l'ordre
    # est la plus basse de tout src/web/.
    ("web/text", "web/dom"), ("web/text", "web/html"), ("web/text", "web/paint"),
    ("web/text", "web/engine"), ("web/text", "web/loader"), ("web/text", "web/wire"),
    ("web/text", "web/url"),
    # L'arbre ne connait ni le peintre, ni le chargeur : la peinture LIT le
    # DOM, le DOM ne sait pas qu'on le peint.
    ("web/dom", "web/paint"), ("web/dom", "web/loader"),
    # Le peintre ne connait pas l'analyseur : il lit un arbre, pas un flux.
    ("web/paint", "web/html"),
    # Et l'analyseur ne connait pas le peintre.
    ("web/html", "web/paint"),
}

# LA FAMILLE QUE LE J1 N'AVAIT PAS BESOIN DE FERMER : aucun module de
# src/web/ autre que web/renderer n'inclut daemon/. C'est ce qui interdit
# MECANIQUEMENT a HtmlPage de journaliser (§7.6). L'exemption nommee
# ("web/renderer", "daemon") -- le Journal du moteur -- reste la seule, et
# elle reste VISIBLE dans la sortie.
for _module in ("web/text", "web/url", "web/dom", "web/html", "web/paint",
                "web/loader", "web/engine", "web/wire"):
    INTERDIT.add((_module, "daemon"))
```

Et la table, qui remplace le `EN_TETES = {}` de l'étape 1 :

```python
# LA TABLE D'EN-TETES PAR ARETE -- LA REGLE R-C1 DU §4.2, ET LA SEULE FORME
# SOUS LAQUELLE ELLE EST VERIFIABLE.
#
# web/dom, web/html et web/paint ont le droit de NOMMER web/engine, mais
# seulement par ses deux FEUILLES. interrupt.hpp et halt.hpp n'incluent
# RIEN de web/ ; page.hpp, lui, inclut web/wire/wire.hpp (page.hpp:11) --
# l'inclure depuis web/dom traînerait LE PROTOCOLE DU FIL DANS L'ARBRE, et
# web/engine (HtmlPage) reviendrait en sens inverse. Le cycle passerait par
# deux aretes parfaitement AUTORISEES, et aucun outil qui compare des
# repertoires ne le verrait.
#
# ⚠️ UNE ARETE ABSENTE DE CETTE TABLE EST LIBRE. La table restreint ce
# qu'elle nomme, jamais le reste : sans cela, chaque include de render/ ou
# de common/ demanderait une entree, et la table deviendrait un inventaire
# que personne ne tiendrait a jour.
#
# web/loader n'a QUE interrupt.hpp : il ne met rien en page, donc il n'a
# rien a arreter a mi-chemin. Precedent deja en place (loader.hpp:9).
EN_TETES = {
    ("web/dom", "web/engine"): {"web/engine/interrupt.hpp", "web/engine/halt.hpp"},
    ("web/html", "web/engine"): {"web/engine/interrupt.hpp", "web/engine/halt.hpp"},
    ("web/paint", "web/engine"): {"web/engine/interrupt.hpp", "web/engine/halt.hpp"},
    ("web/loader", "web/engine"): {"web/engine/interrupt.hpp"},
}
```

⚠️ **`R-C2` n'entre PAS dans cet outil, et il faut le dire ici plutôt que de le découvrir en
tâche 7.** « Aucun type de `web/engine` n'apparaît dans une signature de `web/dom` ni de
`web/paint` » est une règle sur les **signatures**, pas sur les inclusions : un fichier qui
nomme `SourcePos` sans inclure `page.hpp` ne compilerait pas, donc R-C1 l'attrape par
ricochet — mais un `web/dom` qui recevrait un jour `page.hpp` par une inclusion transitive
échapperait aux deux. R-C2 reste tenue **par la revue et par le compilateur**, et le
`couches.py` de ce jalon ne prétend pas la vérifier.

**3b — le corps de mesure d'`atteignabilite.py`.** `analyse()` remplace son `return {}` :

```python
def analyse(racine, travail, cible):
    """Rend {chemin_objet_relatif_a_src: (jetees, definies)} pour src/web/.

    QUATRE TEMPS : configurer de cote, batir la cible, RELIER LES OBJETS A LA
    MAIN, lire ce que le lieur a jete. Le troisieme temps est le seul qui ne
    va pas de soi : CMake relie `termos` contre libsshos_core.a, et un membre
    d'archive dont aucun symbole n'est requis N'ENTRE PAS DANS LE LIEN --
    il ne produit donc aucune section jetee, aucune ligne, aucun signal. En
    passant les .o un a un, TOUT entre, et --gc-sections retire alors tout ce
    que main() n'atteint pas, fonction par fonction ET fichier par fichier.
    C'est ce detail-la, et lui seul, qui fait la difference entre cet outil
    et balayage.py."""
    build = os.path.join(travail, "build")
    shutil.rmtree(build, ignore_errors=True)
    _run(["cmake", "-S", racine, "-B", build, "-DCMAKE_BUILD_TYPE=Release",
          "-DCMAKE_CXX_FLAGS=-ffunction-sections -fdata-sections"])
    _run(["cmake", "--build", build, "--target", cible,
          "-j", str(os.cpu_count() or 1)])
    cxx = _compilateur(build)
    objs = _objets(build, cible)
    if not objs:
        raise RuntimeError("aucun objet sous %s/CMakeFiles" % build)
    err = _run([cxx, "-o", os.path.join(travail, cible + "-gc")] + objs +
               ["-Wl,--gc-sections", "-Wl,--print-gc-sections"],
               cwd=build, capture_stderr=True)

    lignes = LIGNE.findall(err)
    # ⚠️ LA GARDE DU SILENCE, SOEUR DE LA RACINE VIDE DE couches.py : un
    # lieur qui ignore --print-gc-sections rend zero ligne, ce qui a la
    # forme EXACTE d'un arbre parfaitement atteint. Sur ce depot, un lien
    # complet en produit plusieurs centaines (638 mesurees au commit
    # 92988fa, dont 81 sous src/web/) : zero n'est pas un resultat, c'est
    # une panne.
    if not lignes:
        raise RuntimeError(
            "l'editeur de liens n'a signale AUCUNE section jetee : "
            "--print-gc-sections n'est pas supporte, rien n'a ete mesure")

    par_obj = {}
    for section, obj in lignes:
        if "/src/web/" not in obj.replace(os.sep, "/"):
            continue
        # `.text` SEULEMENT, ET JAMAIS UNE COMDAT. Le lien jette aussi des
        # `.group`, des `.data.rel.local.DW.ref.__gxx_personality_v0` et des
        # `.text.NOM[NOM]` -- ces dernieres etant les fonctions en ligne et
        # les instanciations de gabarits, qui ne sont pas du code mort mais
        # du code qui n'avait pas a etre emis ici. Les compter noierait le
        # signal sous std::basic_string::_M_dispose.
        if not section.startswith(".text.") or "[" in section:
            continue
        sym = section[len(".text."):]
        for p in PREFIXES:
            if sym.startswith(p):
                sym = sym[len(p):]
        par_obj.setdefault(os.path.abspath(os.path.join(build, obj)), set()).add(sym)

    resultat = {}
    for obj, syms in par_obj.items():
        d = _demangle(sorted(syms))
        # `sshos::` SEULEMENT : le reste est de la plomberie de la
        # bibliotheque standard emise dans nos objets (std::_Function_handler
        # d'une lambda locale, par exemple), jamais du code de ce projet.
        jetees = {d[s] for s in syms if d[s].startswith("sshos::")}
        if not jetees:
            continue
        rel = obj[obj.replace(os.sep, "/").index("/src/web/") + 1:]
        resultat[rel] = (sorted(jetees), _definies(obj))
    return resultat
```

---

- [ ] **Étape 4 : le relancer et constater le succès**

```bash
cd /home/storm/dev/termos
python3 tools/couches.py --essai ; echo "rc=$?"
python3 tools/couches.py --strict ; echo "rc=$?"
python3 tools/atteignabilite.py --essai ; echo "rc=$?"
python3 tools/atteignabilite.py --strict --travail /var/tmp/atteignabilite ; echo "rc=$?"
```

Attendu, **mesuré au commit `92988fa`** :

```
ESSAI (arete fabriquee) : src/web/js/faux.cpp (web/js -> web/dom) via web/dom/document.hpp -- trouvee, arete interdite
ESSAI (arete fabriquee) : src/web/dom/faux.cpp (web/dom -> web/engine) via web/engine/page.hpp -- trouvee, en-tete hors table (R-C1)
ESSAI (temoins negatifs) : 3 arete(s) legitime(s) laissee(s) passer
=== l'epreuve reussit : l'arete interdite ressort ===
rc=0

EXEMPTE  : web/renderer/renderer.cpp (web/renderer -> daemon) via daemon/journal.hpp -- Journal, à promouvoir dans common/ (dette notée)
=== 0 arete(s) interdite(s) ===
rc=0

ESSAI temoin  : sshos::web::Interrupt::reset() absente, comme il se doit
ESSAI mutant  : sshos::web::Interrupt::reset() ressort, comme il se doit
=== l'epreuve reussit : le retrait connu ressort, et lui seul ===
rc=0

=== 0 fonction(s) de src/web/ jetee(s) par l'editeur de liens ===
rc=0
```

**Coûts mesurés, pour que personne ne croie à un blocage :** un balayage `--strict` prend
**≈ 21 s** (configuration + build de `termos` sur 12 cœurs + relien) ; `--essai` en prend
**≈ 46 s**, puisqu'il bâtit deux arbres. **Premier plan, jamais `&` ni `nohup`** : deux
agents s'y sont bloqués définitivement sur ce projet.

**La discrimination, à faire réellement, pas à supposer** (règle du §16.3) :

1. **Vider une valeur de la table** — `("web/dom", "web/engine"): set()` — puis
   `python3 tools/couches.py --essai`. Attendu : `ECHEC DE L'EPREUVE :
   src/web/dom/vrai.cpp (web/dom -> web/engine) via web/engine/interrupt.hpp refusee A TORT`,
   rc=1. C'est le témoin négatif qui mord. **Restaurer.**
2. **Retirer une des onze paires** — par exemple `("web/paint", "web/html")` — puis relancer
   `--strict` sur un arbre où l'on aura fabriqué l'include correspondant. Rien à faire au J2 :
   ces répertoires n'existent pas encore, et **c'est déclaré tel quel dans le rapport de
   tâche** — les onze arêtes ne sont pas discriminées par un test à la tâche 0 ; elles le
   seront mécaniquement dès la tâche 2, où les quatre modules existent.
3. **Casser le filtre COMDAT** — retirer `or "[" in section` — puis
   `python3 tools/atteignabilite.py --strict`. Attendu : la sortie passe de 0 à des dizaines
   d'entrées `std::` et `sshos::` en ligne, c'est-à-dire du bruit qui rend l'outil inutile.
   **Restaurer.**
4. **Lier le mauvais binaire** — `python3 tools/atteignabilite.py --essai --cible
   termos_tests`. Attendu : `ECHEC DE L'EPREUVE : sshos::web::Interrupt::reset() ne ressort
   PAS de l'arbre MUTANT`. **C'est l'épreuve qui défend la règle « jamais `termos_tests` »**,
   et elle est mécanique. (Mesuré à la main sur ce dépôt : sur le même arbre mutant, lier
   `termos_tests` sort à la place `sshos::web::run_renderer(int)` et sa section froide
   `unlikely.` — un faux positif sur le point d'entrée du moteur.)

---

- [ ] **Étape 5 : commiter**

```bash
cd /home/storm/dev/termos
git add tools/atteignabilite.py tools/couches.py
git commit -m "tools(navigateur): les deux filets du jalon 2, eprouves contre un retrait connu

couches.py gagne les onze aretes du §4.3, la famille daemon et une table
d'en-tetes par arete : R-C1 devient verifiable, et --essai la fabrique avec
trois temoins negatifs qui interdisent a une table de tout refuser.

atteignabilite.py n'existait pas. Il relie les objets un a un -- jamais
l'archive, ou un module jamais tire ne produirait aucun signal -- avec
--gc-sections --print-gc-sections, et son --essai mesure DEUX arbres : le
temoin sans le retrait, le mutant avec. Il lie termos, jamais termos_tests."
```

---
---

## Tâche 1 : `Halt`, et la mise en page qui reprend

**Contexte.** `Page::layout()` rend `void` (`page.hpp:46`), et `RendererCore::run()` pose
`st.needs_layout = false` **inconditionnellement** juste après l'appel (`renderer.cpp:442` —
recompté à la main sur le fichier ; `:441` est `clamp_scroll(st)`). Une mise en page
interrompue par un `Stop` est donc traitée comme terminée : le document reste à moitié replié,
et **aucun chemin ne peut le finir** — `needs_layout` ne redevient vrai qu'à un changement de
largeur (`renderer.cpp:322`) ou à un nouveau chargement. Ce n'est pas un oubli d'écriture,
c'est **une valeur de retour absente**.

Cette tâche ouvre le canal, corrige le site, et emporte avec elle la contradiction de datation
du §3.2 — quatre commentaires du J1 annoncent le document HTML « au J4 » alors que le §13 du
maître le place au J2.

⚠️ **Cette tâche corrige aussi le §5.3 de la spec, et la correction est MESURÉE.** Le §5.3
écrit `st.needs_layout = (h != Halt::Done);` et démontre la terminaison ainsi : « un `Stop`
pompé pendant la mise en page a été empilé dans `inbox_` par `pump()` en plus d'avoir armé le
drapeau ; le sommet de boucle le traite d'abord, puis la passe de mise en page fait
`interrupt_->reset()` avant l'appel ». **La trace est juste pour un `Stop`, et fausse pour les
deux AUTRES causes d'arrêt.** `pump()` rend `true` sur trois évènements :

| Cause | Ligne | Empile-t-elle dans `inbox_` ? | Redevient-elle fausse ? |
|---|---|---|---|
| un `Stop` décodé | `renderer.cpp:241` | **oui** | oui, dès qu'il est dépilé |
| le pair a fermé (`recv` rend 0) | `renderer.cpp:247` | **non** | **jamais** : `recv` rendra 0 pour toujours |
| protocole félon (`dec_.failed()`) | `renderer.cpp:244` | non | **jamais** : `failed_` n'est écrit qu'à `true` (`common/framing.cpp:11`) |

Écrit tel quel, le correctif fait donc **tourner `run()` indéfiniment** quand le démon a fermé
son bout du tube. Ce n'est pas une déduction : appliqué à `dc186ff`,
`web_renderer_the_engine_socket_closing_during_a_long_layout_aborts_it_too` **ne rend plus la
main** et le superviseur du harnais le tue au bout de son délai. Le correctif porte donc un
garde, et ce garde est discriminé par deux cas qui existent déjà.

**Fichiers :**
- Créer : `src/web/engine/halt.hpp`
- Modifier : `src/web/engine/page.hpp:10` (l'include), `:18` (« au J4 » → « au J2 »),
  `:46` (la virtuelle), `:119` (« (J4) » → « (J2) »), `:125` (l'override)
- Modifier : `src/web/engine/page.cpp:250` (la signature), `:282` et `:296` (les deux sorties
  d'interruption), `:302` (le retour final)
- Modifier : `src/web/renderer/renderer.hpp:52` (« au J4 » → « au J2 »), plus un membre privé
  `pair_ferme_` et une méthode privée `arret_definitif()`
- Modifier : `src/web/renderer/renderer.cpp:1` (l'include), `:247` (l'EOF devient définitif),
  `:436-442` (le correctif)
- Modifier : `src/web/loader/loader.cpp:104-110` (le commentaire perd sa clause)
- Test : `tests/test_web_renderer.cpp` (un cas neuf, deux cas réécrits),
  `tests/test_web_page.cpp` (les 29 sites d'appel deviennent des assertions)

**Interfaces :**
- Consomme :
  - `class Interrupt` — `void poll()`, `void request_stop()`,
    `[[nodiscard]] bool stopped() const`, `void reset()`,
    `static constexpr size_t kPollInterval = 256` (`web/engine/interrupt.hpp:20-83`).
  - `struct SourcePos { size_t offset = 0; }` (`page.hpp:16`) — **figé, non touché.**
  - `PlainTextPage::layout_count_for_tests() const -> uint32_t` (`page.hpp:135`).
  - `RendererCore::feed`, `::pump(int)`, `::set_interrupt(Interrupt&)`,
    `::tabs_for_tests() const`, `::failed() const` (`renderer.hpp`).
  - Les aides déjà présentes dans `tests/test_web_renderer.cpp` : `request_bytes()` (`:53`),
    `decode_back()` (`:25`), `layout_count(const RendererCore&, TabId)` (`:68`),
    `struct TempFile` (`:604`).
- Produit :
  - `enum class sshos::web::Halt : uint8_t { Done, Stopped };` — `src/web/engine/halt.hpp`,
    **en-tête feuille**, n'inclut que `<cstdint>`.
  - `[[nodiscard]] virtual Halt Page::layout(uint16_t cols, Interrupt& in) = 0;`
  - `[[nodiscard]] Halt PlainTextPage::layout(uint16_t cols, Interrupt& in) override;`
  - `[[nodiscard]] bool RendererCore::arret_definitif() const` — **privée**, appelée à
    `renderer.cpp:442`, jamais orpheline.
  - `bool RendererCore::pair_ferme_` — **privé**, posé par `pump()`.

⚠️ **Ce que la tâche 2 consommera, et qui doit être vrai dès ici :** `HtmlPage::layout()` et
`make_page()` s'écrivent contre `Halt` tel quel. `halt.hpp` n'inclut **rien** de `web/` — c'est
ce qui permettra à `web/dom`, `web/html` et `web/paint` de le nommer sans traîner
`web/wire/wire.hpp` derrière eux (R-C1), et `tools/couches.py` de la tâche 0 le vérifie.

---

- [ ] **Étape 1 : écrire le test qui échoue**

Un seul cas neuf, et il traverse tout : `RendererCore` → `Loader` → `PlainTextPage::layout` →
`Interrupt` → `pump`. Il se place dans `tests/test_web_renderer.cpp` **après** la fermeture de
l'espace anonyme qui définit `TempFile` (`:618`) — le mettre plus haut ne compilerait pas.
L'emplacement retenu est juste avant le commentaire
`// `pump()` ALIMENTE, IL NE TRAITE PAS`.

```cpp
// LA MOITIE MANQUANTE DU CONTRAT D'INTERRUPTION, VUE DE BOUT EN BOUT.
//
// Au J1, `layout()` rendait `void` et `run()` posait `st.needs_layout =
// false` INCONDITIONNELLEMENT (renderer.cpp:442) : une mise en page
// interrompue par un `Stop` etait traitee comme TERMINEE. L'utilisateur qui
// appuyait sur Echap pendant la mise en page d'un gros fichier gardait un
// document tronque JUSQU'A CE QU'IL REDIMENSIONNE SA FENETRE -- c'est la
// seule autre facon dont `needs_layout` redevenait vrai (renderer.cpp:322).
//
// LE `Stop` EST DEJA DANS LE TUBE AVANT LA NAVIGATION : `pump()`, appelee
// depuis la Source de l'Interrupt PENDANT le balayage de la ligne, le lit
// et l'empile dans `inbox_` sans le traiter. Rien ici ne depend d'une
// horloge : le balayage cede la main par blocs de kScanChunk (4096) et
// Interrupt::poll() consulte sa source un passage sur kPollInterval (256),
// donc l'arret tombe au 1 048 576e octet -- tres en deca des 2 000 000.
TEST(web_renderer_an_interrupted_layout_is_resumed_within_the_same_feed) {
  // UN FICHIER, PAS UN data: GEANT : Navigate.url est plafonne a kMaxUrlBytes
  // (64 Kio, web/wire/wire.cpp) -- meme raison que
  // web_renderer_stop_aborts_a_long_layout, juste au-dessus.
  const std::string enorme(2'000'000, 'x');
  TempFile fichier("termos_j2_reprise.txt", enorme);

  int fds[2];
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
  struct FdGuard {
    int a, b;
    ~FdGuard() {
      ::close(a);
      ::close(b);
    }
  } guard{fds[0], fds[1]};

  RendererCore core;
  Interrupt interrupt([&] { return core.pump(fds[0]); });
  core.set_interrupt(interrupt);
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 80, 20}}}));

  const std::string stop_bytes = encode(ToEngine{Stop{0}});
  REQUIRE(::write(fds[1], stop_bytes.data(), stop_bytes.size()) ==
          static_cast<ssize_t>(stop_bytes.size()));

  (void)core.feed(request_bytes({ToEngine{Navigate{0, "file://" + fichier.path}}}));

  const auto it = core.tabs_for_tests().find(0);
  REQUIRE(it != core.tabs_for_tests().end());
  REQUIRE(it->second.page != nullptr);

  // DEUX PASSES, PAS UNE. Un compteur a 1 dirait « jamais interrompue » --
  // le cas ne prouverait alors rien du tout, et c'est exactement ainsi qu'un
  // cas de reprise devient complaisant.
  CHECK_EQ(layout_count(core, 0), uint32_t(2));
  // ET LE DOCUMENT EST COMPLET QUAND feed() REND LA MAIN. 2 000 000
  // caracteres sans la moindre espace, sur 80 colonnes : 25 000 rangees
  // pleines, exactement. Une hauteur partielle dirait « interrompue et
  // jamais reprise », c'est-a-dire le defaut que ce cas existe pour tuer.
  CHECK_EQ(it->second.page->height(), uint32_t(25000));
}
```

---

- [ ] **Étape 2 : le lancer et constater l'échec**

Lancer :
`cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_renderer_an_interrupted`

Attendu : **ÉCHEC**, aux deux valeurs exactes ci-dessous (relevées en exécutant réellement ce
cas contre `92988fa`) :

```
- web_renderer_an_interrupted_layout_is_resumed_within_the_same_feed
  FAIL tests/test_web_renderer.cpp:892  CHECK_EQ(layout_count(core, 0), uint32_t(2))
       obtenu = 1
       attendu = 2
  FAIL tests/test_web_renderer.cpp:893  CHECK_EQ(it->second.page->height(), uint32_t(25000))
       obtenu = 0
       attendu = 25000

1 cas, 1 en echec, 2 assertions echouees
```

⚠️ **`obtenu = 0`, et pas « une hauteur partielle ».** C'est ce qui identifie la sortie
d'interruption réellement empruntée : l'arrêt tombe dans le **balayage** de la ligne
(`page.cpp:282`), avant que `wrap_line()` n'ait produit la moindre rangée. Le savoir sert à
l'étape 4 : c'est cette sortie-là que ce cas discrimine.

---

- [ ] **Étape 3 : l'implémentation minimale**

**3a — `src/web/engine/halt.hpp`, l'en-tête feuille.**

```cpp
// src/web/engine/halt.hpp -- POSÉ À CÔTÉ D'interrupt.hpp, ET POUR LA MÊME
// RAISON : Interrupt dit « arrête-toi », Halt dit « je me suis arrêté ». Les
// deux moitiés du même contrat, et il n'en existait qu'une au J1.
//
// ⚠️ CET EN-TÊTE EST UNE FEUILLE : il n'inclut RIEN de web/. C'est ce qui
// permet à web/dom, web/html et web/paint de le nommer sans traîner
// web/wire derrière eux (règle R-C1, §4.2), et tools/couches.py le vérifie.
#pragma once
#include <cstdint>

namespace sshos::web {

// ⚠️ CE TYPE EXISTE PARCE QUE `Page::layout()` RENDAIT `void`. RendererCore
// posait `st.needs_layout = false` INCONDITIONNELLEMENT après l'appel
// (web/renderer/renderer.cpp:442) : une mise en page interrompue par un
// « Stop » était traitée comme TERMINÉE, et le document restait à moitié
// replié pour toujours, sans qu'aucun chemin ne puisse le finir. Ce n'est
// pas un oubli d'écriture, c'est une valeur de retour absente.
//
// DEUX VALEURS, PAS TROIS. Un tri-état {Clean, Needed, Abandoned} a été écrit
// puis retiré : `Abandoned` et `Clean` auraient eu exactement la même règle de
// sortie, donc aucun consommateur ne les aurait distingués -- un énumérateur
// sans producteur observable, la faute même que ce jalon existe pour fermer.
enum class Halt : uint8_t {
  Done,     // allé jusqu'au bout : le résultat est COMPLET
  Stopped,  // Interrupt::stopped() est devenu vrai : le résultat est PARTIEL
};

}  // namespace sshos::web
```

**3b — `src/web/engine/page.hpp`.** Quatre points, dont deux ne sont que du texte.

```cpp
#include "web/engine/halt.hpp"       // <-- NEUF, avant interrupt.hpp (ordre alphabétique)
#include "web/engine/interrupt.hpp"
#include "web/wire/wire.hpp"
```

Ligne 18 :

```cpp
// Le contrat que toute page rendra : celle-ci, puis le document HTML au J2.
```

Ligne 46, la virtuelle, avec le paragraphe qui justifie le `[[nodiscard]]` :

```cpp
  // ⚠️ ELLE REND `Halt` DEPUIS LE J2, ET LE `[[nodiscard]]` N'EST PAS
  // DÉCORATIF : une valeur de retour IGNORÉE est indiscernable d'une valeur
  // de retour ABSENTE, et c'est exactement ainsi que le défaut s'était
  // perdu. Elle ne doit jamais être `(void)`-ée -- y compris dans les cas
  // de tests, où chacun des 29 sites d'appel de tests/test_web_page.cpp est
  // devenu une assertion.
  [[nodiscard]] virtual Halt layout(uint16_t cols, Interrupt& in) = 0;
```

Ligne 119 :

```cpp
// jamais relayouté par un défilement. Le futur document HTML (J2) partagera
```

Ligne 125 :

```cpp
  [[nodiscard]] Halt layout(uint16_t cols, Interrupt& in) override;
```

⚠️ **Ne PAS toucher `page.hpp:79` ni `page.hpp:111`.** Ces deux-là disent « la sélection arrive
au plus tôt au **jalon 4** » et c'est **vrai** : la sélection est bien au J4. Un
`sed s/jalon 4/jalon 2/` sur ce fichier les corromprait. Vérifié : `grep -rn 'J4\|jalon 4' src/`
rend huit lignes — quatre à corriger (`loader.cpp:108`, `page.hpp:18`, `page.hpp:119`,
`renderer.hpp:52`), deux sous `src/apps/browser/` qui parlent du **jalon 4 du bureau**
(`browser.hpp:247`, `urlbar.cpp:120`), et ces deux-là.

**3c — `src/web/engine/page.cpp`.** La signature, et **deux** sorties d'interruption — pas
cinq. Les cinq autres consultations de `stopped()` (`:112`, `:155`, `:189`, `:195`, `:230`)
sont des `break` à l'intérieur de `wrap_line()`, qui rend `void` et dont les sorties sont
rattrapées par le `if (in.stopped())` de `:296`. Délimitation vérifiée :
`wrap_line` occupe `85-248`, `layout` occupe `250-302`.

```cpp
Halt PlainTextPage::layout(uint16_t cols, Interrupt& in) {
```

Ligne 282, dans la boucle de balayage par blocs :

```cpp
      if (line_end >= n || source_[line_end] == '\n') break;
      in.poll();
      if (in.stopped()) return Halt::Stopped;
```

Ligne 296, après `wrap_line()` :

```cpp
    in.poll();
    if (in.stopped()) return Halt::Stopped;
```

Et la sortie normale, ligne 302 :

```cpp
    if (i >= n) break;  // \n final : pas de ligne vide fantôme après lui
  }
  return Halt::Done;
}
```

**3d — `src/web/renderer/renderer.hpp`.** Le commentaire, un membre, une méthode.

Ligne 52 :

```cpp
  // ABOUTI. `PlainTextPage` aujourd'hui, le document HTML au J2 -- c'est
```

Dans la section privée, juste après la déclaration de `run()` :

```cpp
  // L'ARRÊT EST-IL DÉFINITIF ? `pump()` rend `true` pour TROIS raisons, et
  // elles ne se ressemblent pas :
  //   - un `Stop` décodé : il a AUSSI été empilé dans `inbox_`, le sommet de
  //     `run()` le dépile, `interrupt_->reset()` le solde, et la seconde
  //     tentative va au bout. C'est une REPRISE ;
  //   - le pair a fermé (`recv` rend 0) : `recv` rendra 0 POUR TOUJOURS ;
  //   - protocole félon : `FrameReader::failed_` n'est jamais remis à faux
  //     (common/framing.cpp:11).
  // Sur les deux dernières, redemander une passe de mise en page est un ROND
  // et pas une reprise : `run()` ne rend plus jamais la main.
  //
  // ⚠️ MESURÉ, PAS DÉDUIT. Sans ce garde,
  // web_renderer_the_engine_socket_closing_during_a_long_layout_aborts_it_too
  // dépasse son délai et le superviseur du harnais le tue, et
  // web_renderer_a_felon_message_during_a_long_layout_aborts_it_too échoue.
  // La trace de terminaison du §5.3 de la spec ne vaut que pour un `Stop` ;
  // elle est complétée ici, pas contredite.
  [[nodiscard]] bool arret_definitif() const { return pair_ferme_ || dec_.failed(); }
```

Et le membre, à la fin de la section privée :

```cpp
  // LE PAIR A FERMÉ SON BOUT DU TUBE. Posé par `pump()` sur un `recv()` à
  // zéro, jamais remis à faux : c'est le sens même du mot. Lu par
  // arret_definitif() seulement.
  bool pair_ferme_ = false;
```

**3e — `src/web/renderer/renderer.cpp`.** L'include (le fichier nomme `Halt` : la règle du
projet est d'inclure ce dont on se sert, et `couches.py` autorise `web/renderer → web/engine`
sans restriction d'en-tête) :

```cpp
#include "web/renderer/renderer.hpp"

#include "web/engine/halt.hpp"
```

`pump()`, ligne 247 :

```cpp
    if (n == 0) {
      pair_ferme_ = true;  // DÉFINITIF : recv() rendra zéro pour toujours
      return true;         // le démon a fermé : rien d'utile ne peut plus arriver
    }
```

La passe de mise en page, lignes 435-444 :

```cpp
        interrupt_->reset();
        const Halt h = st.page->layout(st.cols, *interrupt_);
        // APRÈS LA MISE EN PAGE, JAMAIS AVANT : height() vient de changer,
        // et un st.scroll hérité de l'ancienne hauteur peint un ÉCRAN
        // BLANC dès que le document RACCOURCIT (élargir la fenêtre replie
        // moins). Voir clamp_scroll() plus haut pour la mesure.
        clamp_scroll(st);
        // IL N'Y A PAS DE ROND, IL Y A UNE REPRISE -- et le garde dit
        // lesquelles des trois causes d'arrêt sont reprenables (voir
        // arret_definitif(), renderer.hpp). `une_mise_en_page = true` DANS
        // LES DEUX CAS renvoie au sommet de for(;;), qui dépile d'abord le
        // `Stop` que pump() y a empilé, puis rejoue la passe après un
        // interrupt_->reset().
        //
        // ⚠️ ET CE QUE CETTE REPRISE COÛTE AU J2 : PlainTextPage::layout()
        // fait `rows_.clear()` à sa première ligne, donc la seconde
        // tentative RECOMMENCE, elle ne CONTINUE pas. Un démon félon qui
        // enverrait des `Stop` en rafale ferait donc piétiner le document
        // -- sans jamais figer le moteur, qui lit son socket à chaque tour.
        // C'est la reprise INCRÉMENTALE du §10.2 (tâche 7, `built_at_cols`
        // et la marque monotone) qui fera qu'un `Stop` ne coûte qu'un tour
        // ET que le document avance. À ne pas confondre avec le rond que
        // arret_definitif() ferme, qui est d'une autre nature.
        st.needs_layout = (h != Halt::Done) && !arret_definitif();
        st.dirty = true;
        une_mise_en_page = true;
```

**3f — `src/web/loader/loader.cpp:104-110`.** Le commentaire perd sa clause : la table connaît
**déjà** `.html → text/html` (`loader.cpp:117-118`), et elle a désormais un lecteur.

```cpp
// Devine un type MIME depuis l'extension du chemin, JAMAIS depuis le
// contenu -- un repli EXPLICITE sur "text/plain" pour tout ce que la
// table ne connaît pas, plutôt qu'une chaîne vide ou un silence. La table
// reste minuscule à dessein : chaque entrée ajoutée ici sans un cas qui
// l'exerce redeviendrait une survivante de mutation invisible. « text/html »
// a désormais un LECTEUR -- make_page(), web/engine/make_page.hpp (J2).
```

**3g — `tests/test_web_page.cpp` : les 29 sites deviennent des assertions.**

⚠️ **Le §5.1 de la spec dit « 37 sites `layout(` », et c'est le compte de la CHAÎNE, pas des
appels.** Recompté sur le fichier à `92988fa` : `grep -o 'layout(' | wc -l` rend bien **37**,
mais **huit** sont dans des commentaires (`:217`, `:323`, `:480`, `:482`, `:491`, `:498`,
`:570`, `:589`). Les appels réels sont **29** — `grep -n '\.layout(' | wc -l`. Ne pas
transformer les huit autres : ce sont des phrases.

⚠️ **ET LA TABLE DES TREIZE TÂCHES DE L'OSSATURE PORTE LA MÊME ERREUR** (« Les **37** sites
deviennent des assertions »). Elle vient du §5.1 de la spec, et elle est fausse pour la même
raison. Elle n'est **pas** corrigée ici — l'ossature de ce plan est figée — mais le recompte de
la **tâche 12** la porte comme un écart mesuré, à côté du « neuf sur onze » du §8.4 que la
tâche 3 réduit à huit. **Recompter, jamais citer.**

⚠️ **`CHECK_EQ` NE COMPILE PAS sur un `Halt`, ET C'EST LA PREMIÈRE APPLICATION DE LA RÈGLE
D'ASSERTION DU JALON** (« Décisions transverses », point 1, avant la tâche 0). Le `show()`
générique du harnais fait `os << v` (`tests/harness.hpp:100-105`) et un `enum class` n'a pas
d'`operator<<` ; le compilateur rend `error: no match for 'operator<<' (operand types are
'std::ostringstream' and 'const Halt')`. Un `operator<<` posé dans l'espace anonyme du fichier
de test **ne serait pas trouvé** — la recherche dépendante des arguments regarde dans
`sshos::web`, pas là. **Écrire `CHECK(... == Halt::Done)`**, jamais `CHECK_EQ`, et ne pas
polluer `harness.hpp` avec une spécialisation qui y traînerait un en-tête de `web/`.

L'include, en tête du fichier :

```cpp
#include "web/engine/halt.hpp"
#include "web/engine/interrupt.hpp"
```

La transformation, mécanique, sur les 29 lignes de la forme `X.layout(N, in);` :

```cpp
  CHECK(page.layout(10, in) == Halt::Done);
```

**Quatre sites, et quatre seulement, valent `Halt::Stopped`** — identifiés par leur cas, pas
par leur numéro de ligne (l'ajout de l'include les décale tous de un) :

| Cas | Ce qui arme l'arrêt | Assertion |
|---|---|---|
| `web_page_layout_stops_when_interrupted`, **second bloc** | `in.request_stop()` avant l'appel | `CHECK(page.layout(20, in) == Halt::Stopped);` |
| `web_page_layout_stops_inside_a_single_enormous_line` | `Interrupt in([] { return true; })` | `CHECK(page.layout(10, in) == Halt::Stopped);` |
| `web_page_layout_stops_inside_a_single_line_of_many_short_words` | source vraie après le décodage | `CHECK(page.layout(10, in) == Halt::Stopped);` |
| `web_page_layout_stops_inside_a_single_gigantic_word` | idem | `CHECK(page.layout(10, in) == Halt::Stopped);` |

Le **premier** bloc de `web_page_layout_stops_when_interrupted` (celui sans arrêt) et les deux
témoins `complete.layout(10, libre)` valent `Halt::Done`, comme les 22 autres.

**3h — `tests/test_web_renderer.cpp` : deux cas dont la PROPRIÉTÉ a changé.**

Ce sont les deux seuls du dépôt que le correctif rend faux, et leur rougeur est **le résultat
attendu**, pas un dommage : ils affirmaient qu'un `Stop` laisse le document tronqué **quand
`feed()` rend la main**. Ce n'est plus vrai — c'est tout l'objet de la tâche.

Dans `web_renderer_stop_aborts_a_long_layout`, la dernière assertion
(`CHECK(it->second.page->height() < 1000u);`) devient :

```cpp
  // DEUX PASSES : la premiere est bien interrompue -- c'est ce que ce cas a
  // toujours prouve -- et la seconde va au bout, ce que le J1 ne savait pas
  // faire. La hauteur seule ne distinguerait plus « interrompue puis
  // reprise » de « jamais interrompue » : il faut le compteur.
  CHECK_EQ(layout_count(core, 0), uint32_t(2));
  CHECK_EQ(it->second.page->height(), uint32_t(25000));
```

Dans `web_renderer_a_resize_after_a_stop_is_not_itself_aborted`, la ligne
`CHECK(it_avant->second.page->height() < 1000u);  // bien interrompue` devient :

```cpp
  CHECK_EQ(layout_count(core, 0), uint32_t(2));      // interrompue PUIS reprise
  CHECK_EQ(it_avant->second.page->height(), uint32_t(25000));
```

et sa dernière assertion, `CHECK(it_apres->second.page->height() > 1000u);`, se resserre —
2 000 000 caractères sur 40 colonnes font exactement 50 000 rangées, et une borne molle ne
distinguerait plus rien :

```cpp
  CHECK_EQ(it_apres->second.page->height(), uint32_t(50000));
```

⚠️ **Les deux autres cas de cette famille ne changent PAS**, et c'est le garde
`arret_definitif()` qui les préserve :
`web_renderer_a_felon_message_during_a_long_layout_aborts_it_too` et
`web_renderer_the_engine_socket_closing_during_a_long_layout_aborts_it_too` gardent leur
`CHECK(it->second.page->height() < 1000u)` **tel quel**. Ils deviennent, sans une ligne de
plus, les deux cas qui discriminent le garde.

---

- [ ] **Étape 4 : le relancer et constater le succès**

```bash
cd /home/storm/dev/termos
cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests
```

Attendu : **la suite entière au vert**, avec exactement **un cas de plus** qu'au départ
(mesuré : 1 579 → 1 580 ; **recompter, ne jamais citer ce chiffre comme un critère** — le
critère est « zéro échec »).

```
1580 cas, 0 en echec, 0 assertions echouees
```

Puis la campagne courte, en Debug (ASan/UBSan), parce que `Halt` traverse une virtuelle :

```bash
cmake --build build-debug -j"$(nproc)" && ./build-debug/termos_tests web_
```

Et les deux filets de la tâche 0, qui doivent rester verts sur l'arbre neuf :

```bash
python3 tools/couches.py --strict ; echo "rc=$?"
python3 tools/atteignabilite.py --strict --travail /var/tmp/atteignabilite ; echo "rc=$?"
```

⚠️ `atteignabilite.py --essai` **reste valide après cette tâche** : son ancre est
`interrupt_->reset();`, deux occurrences dans `renderer.cpp`, et la tâche 1 n'en retire ni
n'en ajoute. Si le compte a bougé, l'épreuve le dit d'elle-même et s'arrête.

**La discrimination, à faire réellement — trois retraits, trois rouges mesurés.** Chacun se
fait en modifiant le fichier, en **touchant** sa mtime, en rebâtissant, en relançant, puis en
restaurant. ⚠️ **Restaurer par `cp` + `touch`, jamais par une copie qui préserve la mtime :**
`make` relierait sans recompiler et garderait le mutant en silence — le piège est documenté
sur ce dépôt et il a été reproduit pendant la préparation de cette tâche.

1. **Retirer `&& !arret_definitif()`** de `renderer.cpp:442`. Attendu, mesuré :

   ```
     FAIL tests/test_web_renderer.cpp:…  CHECK(it->second.page->height() < 1000u)
     FAIL web_renderer_the_engine_socket_closing_during_a_long_layout_aborts_it_too  timeout : le cas n'a pas rendu la main en 30000 ms
   1580 cas, 2 en echec
   ```

   Le premier est le cas félon, le second est **le rond** : `run()` ne rend plus la main.

2. **Faire rendre `Halt::Done` à `page.cpp:282`** (la sortie du balayage). Attendu, mesuré :
   **trois** cas de `test_web_renderer.cpp` en échec —
   `web_renderer_stop_aborts_a_long_layout`,
   `web_renderer_an_interrupted_layout_is_resumed_within_the_same_feed` et
   `web_renderer_a_resize_after_a_stop_is_not_itself_aborted` — chacun avec
   `obtenu = 1 / attendu = 2` puis `obtenu = 0 / attendu = 25000`.

3. **Faire rendre `Halt::Done` à `page.cpp:296`** (la sortie des lignes). Attendu, mesuré :
   les **quatre** assertions `== Halt::Stopped` de `test_web_page.cpp` en échec, et elles
   seules.

**Les deux sorties d'interruption sont donc discriminées, et le garde aussi.** Rien n'est à
déclarer non discriminé dans le rapport de cette tâche — sauf, s'il apparaît, un écart
constaté à l'exécution, qui se déclare alors tel quel et jamais couvert par un test
complaisant.

---

- [ ] **Étape 5 : commiter**

```bash
cd /home/storm/dev/termos
git add src/web/engine/halt.hpp src/web/engine/page.hpp src/web/engine/page.cpp \
        src/web/renderer/renderer.hpp src/web/renderer/renderer.cpp \
        src/web/loader/loader.cpp tests/test_web_page.cpp tests/test_web_renderer.cpp
git commit -m "fix(navigateur): une mise en page interrompue reprend, et le dit

Page::layout() rendait void : run() posait needs_layout = false
inconditionnellement (renderer.cpp:442), donc une mise en page arretee par
un Stop restait tronquee jusqu'au prochain redimensionnement. Halt ouvre le
canal manquant -- Interrupt dit arrete-toi, Halt dit je me suis arrete.

Le §5.3 de la spec ne demontrait la terminaison que pour un Stop. Mesure :
sur un EOF ou un protocole felon, pump() rend vrai pour toujours et run()
tourne sans fin -- un cas du J1 depassait son delai. D'ou arret_definitif().

Les 29 sites d'appel de test_web_page.cpp deviennent des assertions, et les
quatre commentaires qui dataient le document HTML au J4 disent J2."
```

---

## Tâche 2 : le squelette vertical — `file:///…/p.html` affiche ses paragraphes

**C'est la tâche qui décide de la santé du jalon.** À sa fin, un fichier `.html` posé sur le
disque traverse le chargeur, le décodeur, le flux d'entrée, le tokeniseur, le constructeur
d'arbre, l'arène du DOM, le mode lecture et la grille du fil — **et l'utilisateur voit ses
paragraphes**. Chaque module des tâches 3 à 11 atterrit ensuite dans un chemin d'appel **déjà
vivant**, et son branchement est le changement d'une ligne — ce changement d'une ligne *étant*
la preuve de l'appelant.

Tout ce qui est livré ici est livré dans sa version **la plus mince qui tourne** : un seul
encodage (UTF-8), un flux d'entrée **sans point d'insertion ni compaction**, quatorze états de
tokeniseur au lieu de soixante-dix-sept, un constructeur d'arbre **sans récupération d'erreur**,
un mode lecture qui ne connaît que le **bloc de texte**. Ce n'est pas un bouchon : **aucun de
ces chemins n'est simulé**, ils sont seulement étroits. Ce qui manque manque *explicitement*, et
chaque manque nomme la tâche qui le comble.

⚠️ **Quatre choses que le §17 range hors de cette tâche, et qu'il ne faut donc pas écrire ici :**
la **marque de saleté** (`revision()`, `subtree_modified()`, `propagation_steps_for_tests()`,
`Mutation::touch()`) est la **tâche 7** ; le **point d'insertion** et la **compaction** sont la
**tâche 4** ; **windows-1252**, le **BOM**, `decide()` et le **redémarrage d'encodage** sont la
**tâche 3** ; `<script>`, `a[href]` et l'objet hôte sont les **tâches 9 à 11**. Les écrire par
anticipation, c'est livrer de la surface sans appelant dans la tâche même qui existe pour donner
un appelant à tout le reste.

**Fichiers :**
- Créer : `src/web/dom/node.hpp`
- Créer : `src/web/dom/document.hpp`, `src/web/dom/document.cpp`
- Créer : `src/web/dom/mutation.hpp`, `src/web/dom/mutation.cpp`
- Créer : `src/web/text/encoding.hpp`
- Créer : `src/web/text/decoder.hpp`, `src/web/text/decoder.cpp`
- Créer : `src/web/html/input_stream.hpp`, `src/web/html/input_stream.cpp`
- Créer : `src/web/html/tokenizer.hpp`, `src/web/html/tokenizer.cpp`
- Créer : `src/web/html/tree_builder.hpp`, `src/web/html/tree_builder.cpp`
- Créer : `src/web/html/parser.hpp`, `src/web/html/parser.cpp`
- Créer : `src/web/paint/display_list.hpp`
- Créer : `src/web/paint/reading_mode.hpp`, `src/web/paint/reading_mode.cpp`
- Créer : `src/web/engine/html_page.hpp`, `src/web/engine/html_page.cpp`
- Créer : `src/web/engine/make_page.hpp`, `src/web/engine/make_page.cpp`
- Modifier : `src/web/renderer/renderer.cpp:219-229` (`apply_response()`) et sa liste d'inclusions
- Test : `tests/test_web_dom.cpp` (créer), `tests/test_web_text.cpp` (créer),
  `tests/test_web_html.cpp` (créer), `tests/test_web_paint.cpp` (créer),
  `tests/test_web_engine.cpp` (créer), `tests/test_web_renderer.cpp` (modifier)

⚠️ **Les cinq fichiers de test sont À PLAT dans `tests/`**, jamais dans `tests/web/` : le glob de
`CMakeLists.txt:26` n'est **pas** récursif, un `tests/web/test_dom.cpp` serait ignoré **en
silence** et la suite resterait verte avec un test qui n'existe pas. Et **aucun** de ces vingt
fichiers neufs n'exige de toucher `CMakeLists.txt` : `src/` y est globé en `GLOB_RECURSE`.

**Interfaces :**

- Consomme (jalon 1, vérifié dans le dépôt) :
  - `class sshos::web::Page` — les cinq virtuelles, `web/engine/page.hpp`
  - `struct sshos::web::SourcePos { size_t offset; }` — `page.hpp:16`
  - `class sshos::web::Interrupt` — `poll()`, `stopped()`, `request_stop()`, `reset()`,
    `kPollInterval == 256` ; ⚠️ `poll()` ne consulte sa source qu'**un passage sur 256**
  - `struct sshos::web::Grid`, `WireRow`, `WireRun` — `web/wire/wire.hpp:69-99`
  - `struct sshos::web::Url`, `[[nodiscard]] std::optional<Url> parse_url(std::string_view, const Url* base = nullptr)`
  - `struct sshos::web::Response { RequestId id; bool ok; std::string mime, charset, body, error; }` — `loader.hpp:27-34`
  - `struct sshos::Style { Color fg, bg; uint16_t attrs; }` — `render/cell.hpp:63`, **tel quel**
  - `int sshos::char_width(char32_t)` — `render/width.hpp`
  - `size_t sshos::utf8_decode(std::string_view, size_t, char32_t&)`, `std::string sshos::encode_utf8(char32_t)` — `common/utf8.hpp`
- Consomme (tâche 1 de ce plan) :
  - `enum class sshos::web::Halt : uint8_t { Done, Stopped };` — `web/engine/halt.hpp`
  - `[[nodiscard]] virtual Halt Page::layout(uint16_t cols, Interrupt& in) = 0;`
- Produit — **et les tâches 3 à 12 ne dépendent que de cette liste** :

  ```cpp
  // web/dom/node.hpp
  namespace sshos::web::dom {
  struct NodeId { uint32_t index = 0, gen = 0;
                  [[nodiscard]] constexpr bool valid() const;
                  bool operator==(const NodeId&) const = default; };
  inline constexpr NodeId kNullNode{};
  enum class NodeKind : uint8_t { Document, DocumentType, Element, Text, Comment };
  struct Attr { std::string name, value; };
  struct SourceSpan { size_t begin = 0, end = 0;
                      bool operator==(const SourceSpan&) const = default; };
  }

  // web/dom/document.hpp
  class Document {                       // ni copiable ni assignable
   public:
    Document();
    explicit Document(Url base);
    [[nodiscard]] NodeId root() const;
    [[nodiscard]] bool alive(NodeId) const;
    [[nodiscard]] std::optional<NodeKind> kind(NodeId) const;
    [[nodiscard]] std::optional<NodeId> parent(NodeId) const;
    [[nodiscard]] std::optional<NodeId> first_child(NodeId) const;
    [[nodiscard]] std::optional<NodeId> next_sibling(NodeId) const;
    [[nodiscard]] std::optional<std::string_view> local_name(NodeId) const;
    [[nodiscard]] std::optional<std::string_view> data(NodeId) const;
    [[nodiscard]] std::optional<std::string_view> attr(NodeId, std::string_view) const;
    [[nodiscard]] std::optional<SourceSpan> span(NodeId) const;
    [[nodiscard]] NodeId head() const;
    [[nodiscard]] NodeId body() const;
    [[nodiscard]] NodeId element_by_id(std::string_view) const;
    [[nodiscard]] std::string_view title() const;
    [[nodiscard]] const Url& base_url() const;
    [[nodiscard]] std::optional<NodeId> doctype() const;
    [[nodiscard]] std::optional<std::string_view> doctype_public_id() const;
    [[nodiscard]] std::optional<std::string_view> doctype_system_id() const;
    [[nodiscard]] size_t node_count_for_tests() const;
    static constexpr size_t kMaxNodes = 1u << 20;
  };

  // web/dom/mutation.hpp
  class Mutation {                       // ni copiable ni déplaçable
   public:
    explicit Mutation(Document&);
    [[nodiscard]] NodeId create_element(std::string_view local_name, SourceSpan);
    [[nodiscard]] NodeId create_text(std::string_view data, SourceSpan);
    [[nodiscard]] NodeId create_comment(std::string_view data, SourceSpan);
    [[nodiscard]] NodeId create_doctype(std::string_view name, std::string_view public_id,
                                        std::string_view system_id, SourceSpan);
    [[nodiscard]] bool insert_before(NodeId parent, NodeId child, NodeId before);
    [[nodiscard]] bool remove(NodeId child);
    [[nodiscard]] bool set_attr(NodeId elem, std::string_view name, std::string_view value);
    [[nodiscard]] bool append_data(NodeId text_node, std::string_view data, SourceSpan);
    [[nodiscard]] bool set_data(NodeId node, std::string_view data, SourceSpan);
    void clear_children(NodeId parent);
    [[nodiscard]] bool destroy(NodeId node);
  };

  // web/text/encoding.hpp
  namespace sshos::web::text { enum class Encoding : uint8_t { Utf8 }; }

  // web/text/decoder.hpp
  class Decoder {
   public:
    explicit Decoder(Encoding e);
    [[nodiscard]] Encoding encoding() const;
    [[nodiscard]] std::string decode(std::string_view bytes);
    [[nodiscard]] std::string finish();
  };

  // web/html/input_stream.hpp
  namespace sshos::web::html {
  class InputStream {
   public:
    void append(std::string_view utf8);
    void close();
    [[nodiscard]] bool closed() const;
    [[nodiscard]] int next();
    [[nodiscard]] int peek(size_t k = 0) const;
    void unconsume(size_t n = 1);
    [[nodiscard]] size_t pos() const;
  };

  // web/html/tokenizer.hpp
  struct Attribute { std::string name, value; };
  struct StartTagToken  { std::string name; std::vector<Attribute> attrs;
                          bool self_closing = false; size_t offset = 0, end = 0; };
  struct EndTagToken    { std::string name; size_t offset = 0, end = 0; };
  struct CharacterToken { char32_t ch = 0; size_t offset = 0, end = 0; };
  struct EofToken       { size_t offset = 0, end = 0; };
  using Token = std::variant<StartTagToken, EndTagToken, CharacterToken, EofToken>;
  enum class TokState : uint8_t { Data, TagOpen, EndTagOpen, TagName, BeforeAttributeName,
                                  AttributeName, AfterAttributeName, BeforeAttributeValue,
                                  AttributeValueDoubleQuoted, AttributeValueSingleQuoted,
                                  AttributeValueUnquoted, AfterAttributeValueQuoted,
                                  SelfClosingStartTag, BogusComment };
  enum class Yield : uint8_t { Token, NeedInput, Interrupted, Done };
  class Tokenizer {
   public:
    explicit Tokenizer(InputStream& in);
    [[nodiscard]] Yield next(Token& out, Interrupt& in);
    [[nodiscard]] TokState state_for_tests() const;
  };

  // web/html/tree_builder.hpp
  class TreeBuilder {
   public:
    TreeBuilder(dom::Mutation& mut, dom::NodeId document_root);
    enum class Action : uint8_t { Continue, Stop };
    [[nodiscard]] Action accept(const Token& t);
  };

  // web/html/parser.hpp
  enum class ParseStatus : uint8_t { Done, NeedInput, Interrupted };
  class HtmlParser {
   public:
    HtmlParser(dom::Mutation& mut, dom::NodeId document_root);
    void append(std::string_view utf8);
    void close();
    [[nodiscard]] ParseStatus pump(Interrupt& in);
  };
  }

  // web/paint/display_list.hpp
  namespace sshos::web::paint {
  struct Segment { std::string text; sshos::Style style;
                   std::vector<size_t> col_source; dom::NodeId node; };
  struct RowLine { std::vector<Segment> segments; };
  struct Block   { dom::NodeId owner; std::vector<RowLine> rows; };
  class DisplayList {
   public:
    [[nodiscard]] uint32_t height() const;
    [[nodiscard]] const RowLine& row(uint32_t y) const;
    [[nodiscard]] std::string text_in_range(size_t a, size_t b) const;
    [[nodiscard]] std::optional<size_t> source_at(uint16_t x, uint32_t abs_row) const;
    [[nodiscard]] dom::NodeId node_at(uint16_t x, uint32_t abs_row) const;
    [[nodiscard]] uint32_t blocks_rebuilt_for_tests() const;
  };

  // web/paint/reading_mode.hpp
  class ReadingModeBuilder {
   public:
    [[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols,
                               Interrupt& in, DisplayList& out);
  };
  }

  // web/engine/html_page.hpp
  namespace sshos::web {
  class HtmlPage : public Page {
   public:
    // ⚠️ FORME DE CETTE TÂCHE. La tâche 3 INSÈRE un paramètre au MILIEU et la
    // signature devient, définitivement :
    //     HtmlPage(std::string source, std::string_view charset_label, Url base);
    // `Url` PAR VALEUR, jamais `const Url&` : `Document(Url base)` la prend déjà
    // par valeur et la déplace, donc une référence const forcerait une copie de
    // plus à chaque construction de page.
    HtmlPage(std::string source, Url base);
    [[nodiscard]] Halt layout(uint16_t cols, Interrupt& in) override;
    void paint(Grid& out, uint32_t scroll, uint16_t rows) const override;
    [[nodiscard]] uint32_t height() const override;
    [[nodiscard]] std::string text_in_range(SourcePos a, SourcePos b) const override;
    [[nodiscard]] std::optional<SourcePos> source_at(uint16_t x, uint16_t y,
                                                     uint32_t scroll) const override;
    [[nodiscard]] const dom::Document& document_for_tests() const;
    static constexpr size_t kFeedSlice = 512;
  };

  // web/engine/make_page.hpp
  [[nodiscard]] std::unique_ptr<Page> make_page(const Response& resp, const Url& base);
  }
  ```

- **NON livré par cette tâche, et les tâches suivantes ne doivent pas le supposer présent** —
  à lire comme un contrat, pas comme un oubli :

  | Ce qui manque | Qui le pose |
  |---|---|
  | `Document::revision()`, `subtree_modified()`, `propagation_steps_for_tests()`, `Slot::subtree`, `Mutation::touch()` | tâche 7 |
  | `Block::built_at_revision`, `Block::built_at_cols`, la reconstruction sélective de `rebuild()` | tâche 7 |
  | `Document::force_quirks()` | tâche 6, **avec son écrivain** — c'est-à-dire avec le **cinquième paramètre** de `Mutation::create_doctype()`, sans lequel l'accesseur serait de la mémoire en écriture seule (§15.1 n° 11) |
  | `Encoding::Windows1252`, `encoding_from_label()`, `label_of()`, `bom()`, `decide()`, `kSniffBytes` | tâche 3 |
  | Le paramètre `charset` de `HtmlPage` et de `make_page()` | tâche 3 |
  | `InputStream::write_at_insertion_point()`, `push/pop_insertion_point()`, `has_insertion_point()`, `insert_at()`, `kCompactAt`, `kMaxWrittenBytes`, `base_`, `written_` | tâche 4 |
  | `dom::WriteOutcome` **et le fichier `web/dom/write_outcome.hpp` lui-même** | tâche 4, **qui le crée avec son unique consommateur** |
  | Les 63 autres `TokState`, `entities.hpp`, `ContentMode`, `set_content_mode()`, `DoctypeToken`, `CommentToken` | tâches 5 et 6 |
  | `TreeBuilder::discovered_encoding()`, `HtmlParser::tree_builder()` | tâche 3 (redémarrage d'encodage) |
  | `TreeBuilder::revalidate_open_elements()`, `open_elements_for_tests()`, `Mutation::alive()` | **tâche 6**, avant son unique appelant de production (`HtmlParser::resume_after_script()`, tâche 9) |
  | `Action::SwitchTokenizer` | tâche 6 |
  | `Action::RunScript`, `ParseStatus::AwaitingScript`, `PendingScript`, `pending_script()`, `resume_after_script()`, `suspended()`, `reentry_refusals_for_tests()`, `document_write()` | tâche 9 |
  | `HostValue`, `HostStatus`, `HostObject`, `DomHost` (`web/dom/host.*`) | tâche 10 |
  | `Page::link_at()`, `HtmlPage::link_at()` | tâche 11 |

  ⚠️ **`ParseStatus` n'a TROIS valeurs qu'ici, et `Action` deux**, précisément parce qu'un
  énumérateur sans producteur est le défaut signature au format énumération (§15.2 :
  `Yield::Suspended` a été coupé pour cette raison). `-Wswitch -Werror` rendra l'ajout de la
  quatrième valeur **impossible à oublier** chez son unique consommateur — c'est le mécanisme,
  pas un effet de bord.

---

### 2.1 — La poignée, l'arène, et la porte : créer et lire un arbre

- [ ] **Étape 1 : écrire le test qui échoue**

Créer `tests/test_web_dom.cpp`.

```cpp
#include "web/dom/document.hpp"

#include <string>

#include "harness.hpp"
#include "web/dom/mutation.hpp"
#include "web/dom/node.hpp"

using namespace sshos::web;
using namespace sshos::web::dom;

namespace {

// Sérialisation canonique d'un arbre : c'est l'oracle structurel de tout ce
// fichier, et c'est celui que le rejeu de la porte (§16.1) réutilisera à la
// tâche 10. Les attributs y sont écrits DANS L'ORDRE DE DOCUMENT -- c'est
// exactement la propriété qu'un std::map aurait perdue sans retour.
std::string serialize_tree(const Document& d, NodeId n) {
  if (!d.alive(n)) return "<mort>";
  std::string out;
  switch (*d.kind(n)) {
    case NodeKind::Document: out += "#document"; break;
    case NodeKind::DocumentType: out += "<!DOCTYPE " + std::string(*d.local_name(n)) + ">"; break;
    case NodeKind::Element: out += "<" + std::string(*d.local_name(n)) + ">"; break;
    case NodeKind::Text: out += "\"" + std::string(*d.data(n)) + "\""; break;
    case NodeKind::Comment: out += "<!--" + std::string(*d.data(n)) + "-->"; break;
  }
  out += "(";
  for (std::optional<NodeId> c = d.first_child(n); c; c = d.next_sibling(*c)) {
    out += serialize_tree(d, *c);
  }
  return out + ")";
}

}  // namespace

TEST(web_dom_a_fresh_document_has_a_live_root_and_nothing_else) {
  Document d;
  CHECK(d.root().valid());
  CHECK(d.alive(d.root()));
  CHECK(*d.kind(d.root()) == NodeKind::Document);
  CHECK(!d.first_child(d.root()).has_value());
  CHECK_EQ(d.node_count_for_tests(), size_t(1));

  // LA POIGNÉE NULLE NE RÉSOUT RIEN, ET RIEN N'EST UNE ABSENCE -- jamais une
  // valeur par défaut plausible : un kind() qui rendrait `Document` sur une
  // poignée morte serait un mensonge silencieux.
  CHECK(!kNullNode.valid());
  CHECK(!d.alive(kNullNode));
  CHECK(!d.kind(kNullNode).has_value());
  CHECK(!d.parent(kNullNode).has_value());
  CHECK(!d.local_name(kNullNode).has_value());
  CHECK(!d.span(kNullNode).has_value());
}

TEST(web_dom_the_tree_reads_back_in_document_order) {
  Document d;
  Mutation m(d);

  const NodeId html = m.create_element("html", SourceSpan{0, 6});
  const NodeId body = m.create_element("body", SourceSpan{6, 12});
  const NodeId p = m.create_element("p", SourceSpan{12, 15});
  const NodeId t = m.create_text("bonjour", SourceSpan{15, 22});
  const NodeId q = m.create_element("p", SourceSpan{26, 29});

  // UN NŒUD CRÉÉ EST DÉTACHÉ : vivant, sans parent, invisible dans l'arbre.
  CHECK(d.alive(p));
  CHECK(!d.parent(p).has_value());

  CHECK(m.insert_before(d.root(), html, kNullNode));
  CHECK(m.insert_before(html, body, kNullNode));
  CHECK(m.insert_before(body, p, kNullNode));
  CHECK(m.insert_before(p, t, kNullNode));
  CHECK(m.insert_before(body, q, kNullNode));

  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<body>(<p>(\"bonjour\")<p>())))"));
  CHECK(*d.parent(t) == p);
  CHECK(*d.next_sibling(p) == q);
  CHECK(!d.next_sibling(q).has_value());
  CHECK(*d.span(t) == (SourceSpan{15, 22}));
  CHECK_EQ(d.node_count_for_tests(), size_t(6));

  // LES CINQ ACCÈS NOMMÉS : head() et body() DESCENDENT l'arbre, ils ne sont
  // pas un champ posé à la création -- c'est ce qui les rend justes quand le
  // constructeur d'arbre les synthétise plus tard, dans n'importe quel ordre.
  CHECK(d.body() == body);
  CHECK(d.head() == kNullNode);   // aucun <head> ici : une ABSENCE, pas un body
}

TEST(web_dom_the_second_form_of_insert_before_puts_a_child_in_the_middle) {
  // ⚠️ ORPHELINE DÉCLARÉE N° 7 DU §15.1 : `before != kNullNode` est une VALEUR
  // DE PARAMÈTRE éteinte en production au J2 (le constructeur d'arbre n'ajoute
  // qu'en dernier). Son appelant est DomHost::insertBefore, tâche 10 du plan
  // et J3 du jalon. Elle est TESTÉE ici parce qu'une primitive d'insertion
  // unique n'a d'intérêt que si ses deux formes sont exercées : deux méthodes
  // auraient pu diverger sur la vérification de cycle, une seule ne le peut
  // pas. CE COMMENTAIRE DOIT ÊTRE RETIRÉ le jour où web/bind l'appelle.
  Document d;
  Mutation m(d);
  const NodeId root = d.root();
  const NodeId a = m.create_element("a", SourceSpan{});
  const NodeId b = m.create_element("b", SourceSpan{});
  const NodeId c = m.create_element("c", SourceSpan{});
  CHECK(m.insert_before(root, a, kNullNode));
  CHECK(m.insert_before(root, c, kNullNode));
  CHECK(m.insert_before(root, b, c));
  CHECK_EQ(serialize_tree(d, root), std::string("#document(<a>()<b>()<c>())"));
}
```

- [ ] **Étape 2 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_dom_`
Attendu : ÉCHEC de compilation — « fatal error: web/dom/document.hpp: No such file or directory ».
C'est le rouge attendu d'un module qui n'existe pas ; il ne devient un rouge d'**assertion**
qu'à partir de 2.2.

- [ ] **Étape 3 : l'implémentation minimale**

`src/web/dom/node.hpp` :

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace sshos::web::dom {

// UNE POIGNÉE, JAMAIS UN POINTEUR.
// ⚠️ LA GÉNÉRATION N'EST PAS UNE PRÉCAUTION D'ARÈNE, C'EST LA CONDITION DE
// document.write (J3). Pendant qu'un analyseur est suspendu, un script peut
// retirer un nœud que la pile d'éléments ouverts tient encore. Sans `gen`, une
// case recyclée rend une poignée VALIDE ET FAUSSE : l'analyseur reprend en
// insérant sous le mauvais parent. Ni le compilateur, ni ASan, ni un test ne le
// voient. Et l'ajouter au J3 change la TAILLE de NodeId et chaque comparaison
// dans web/dom, web/html, web/paint, web/bind : c'est une réécriture
// transverse, donc c'est livré maintenant.
// ⚠️ `gen` NE VAUT JAMAIS 0 SUR UN NŒUD VIVANT, et le rebouclage SAUTE zéro.
struct NodeId {
  uint32_t index = 0;
  uint32_t gen = 0;
  [[nodiscard]] constexpr bool valid() const { return gen != 0; }
  bool operator==(const NodeId&) const = default;
};

inline constexpr NodeId kNullNode{};

enum class NodeKind : uint8_t { Document, DocumentType, Element, Text, Comment };

struct Attr {
  std::string name, value;
};

// UNE ÉTENDUE DANS LA SOURCE, EN OCTETS DU FLUX DÉCODÉ.
// ⚠️ DEUX size_t NUS ET NON DEUX SourcePos (règle R-C2) : SourcePos vit dans
// web/engine/page.hpp, qui inclut web/wire/wire.hpp (page.hpp:11). Le nommer
// ici traînerait le protocole du fil dans l'arbre, et web/engine reviendrait en
// sens inverse -- un cycle d'en-têtes que couches.py ne cherche pas. C'est
// web/engine qui convertit, dans HtmlPage, en un seul endroit.
struct SourceSpan {
  size_t begin = 0;
  size_t end = 0;
  bool operator==(const SourceSpan&) const = default;
};

}  // namespace sshos::web::dom
```

`src/web/dom/document.hpp` :

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "web/dom/node.hpp"
#include "web/url/url.hpp"

namespace sshos::web::dom {

// ⚠️ AUCUNE MÉTHODE PUBLIQUE NON-const, SANS AUCUNE EXCEPTION. Ce n'est pas un
// style, c'est LA mécanique de « il n'existe pas d'autre porte à oublier de
// brancher » : Mutation est le SEUL friend, donc le seul chemin d'écriture,
// donc le seul endroit où une invalidation peut être oubliée (§9, tâche 7). Un
// constructeur d'arbre qui voudrait contourner la porte NE COMPILE PAS.
//
// ⚠️ LES DEUX CONSTRUCTEURS SONT UNE DÉVIATION DÉCLARÉE : le §8.2 de la spec
// n'écrit que `Document()`. `Document(Url)` est ajouté ici parce que la base
// du document doit être posée quelque part et qu'un SETTER public serait
// exactement la seconde porte que la phrase ci-dessus interdit. Un
// constructeur n'est pas une méthode non-const : l'invariant porte sur ce qui
// peut écrire APRÈS construction. Le jour où <base href> arrive (J4), c'est
// Mutation qui gagnera le verbe, jamais Document.
class Document {
 public:
  Document();
  explicit Document(Url base);
  Document(const Document&) = delete;
  Document& operator=(const Document&) = delete;

  [[nodiscard]] NodeId root() const { return root_; }

  // index dans les bornes ET génération concordante.
  [[nodiscard]] bool alive(NodeId n) const;

  // TOUS LES LECTEURS RENDENT UN optional ET SONT [[nodiscard]]. Une poignée
  // périmée doit produire une ABSENCE que l'appelant est OBLIGÉ de regarder.
  [[nodiscard]] std::optional<NodeKind> kind(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> parent(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> first_child(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> next_sibling(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> local_name(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> data(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> attr(NodeId n, std::string_view name) const;
  [[nodiscard]] std::optional<SourceSpan> span(NodeId n) const;

  // LES CINQ ACCÈS NOMMÉS -- exactement ceux que web/bind exposera au J3.
  // head() et body() DESCENDENT l'arbre (root -> <html> -> <head>/<body>)
  // plutôt que de mémoriser une poignée : un champ posé à la synthèse
  // mentirait le jour où un script déplace l'élément, et le J2 n'a aucune
  // raison de payer cette dette-là.
  // APPELANTS DE PRODUCTION : body() <- ReadingModeBuilder::rebuild(), dès
  // cette tâche. head(), element_by_id(), title() et base_url() attendent les
  // tâches 11 (<title> dans Status, défilement de fragment, résolution d'un
  // a[href] cliqué) -- ORPHELINES DÉCLARÉES jusque-là, et CES QUATRE LIGNES
  // DOIVENT ÊTRE RETIRÉES quand la tâche 11 les branche.
  [[nodiscard]] NodeId head() const;
  [[nodiscard]] NodeId body() const;
  [[nodiscard]] NodeId element_by_id(std::string_view id) const;
  [[nodiscard]] std::string_view title() const;
  [[nodiscard]] const Url& base_url() const { return base_; }

  // LE DOCTYPE, POSÉ ET LISIBLE. Ses champs exotiques n'ont pas de lecteur
  // avant le mode quirks (J4) -- mais un champ ÉCRIT ET NON LISIBLE serait
  // pire qu'une méthode sans appelant : de la mémoire en écriture seule.
  // ⚠️ `force_quirks()` N'EST PAS ICI : son écrivain est DoctypeToken, que le
  // tokeniseur ne produit qu'à la tâche 6. L'accesseur y arrive AVEC lui, ET
  // AVEC LE CINQUIÈME PARAMÈTRE DE `Mutation::create_doctype()` -- le poser
  // sans ce paramètre ferait de l'accesseur un lecteur de mémoire que rien
  // n'écrit, et le §15.1 n° 11 juge ça PIRE qu'une méthode sans appelant.
  [[nodiscard]] std::optional<NodeId> doctype() const;
  [[nodiscard]] std::optional<std::string_view> doctype_public_id() const;
  [[nodiscard]] std::optional<std::string_view> doctype_system_id() const;

  [[nodiscard]] size_t node_count_for_tests() const { return live_; }

  // LE PLAFOND DE NŒUDS, symétrique de Loader::kMaxFileBytes et pour la même
  // raison : le moteur tourne sous RLIMIT_AS, et kMaxFileBytes (8 Mio) laisse
  // passer ~2,8 M d'éléments à trois octets (`<b>`). PUBLIQUE pour qu'un cas
  // construise une charge EXACTEMENT à la limite.
  static constexpr size_t kMaxNodes = 1u << 20;

 private:
  friend class Mutation;  // LA PORTE UNIQUE

  struct Slot {
    NodeKind kind = NodeKind::Element;
    uint32_t gen = 0;
    NodeId parent, first, last, prev, next;  // `last`/`prev` sont INTERNES :
    std::string name;                        //   dénouer en O(1) les exige,
    std::string data;                        //   rien ne les LIT au J2, donc
    std::vector<Attr> attrs;                 //   aucun accesseur public.
    SourceSpan span;
    bool alive = false;
  };

  // ⚠️ RÉFÉRENCE-STABLE, ET C'EST UNE DÉCISION, PAS UN GOÛT. Un std::deque ne
  // DÉPLACE JAMAIS un créneau existant à l'ajout, donc un string_view rendu
  // par data()/local_name()/attr() survit à la CROISSANCE de l'arène. Avec un
  // std::vector<Slot>, une chaîne SSO se déplace avec le créneau et la vue
  // PEND -- rien en Release, un crash sous ASan au dix-millième nœud,
  // c'est-à-dire seulement sur de vraies pages, au J5a, quand plus personne ne
  // regarde ce fichier. C'est le risque le PLUS PROBABLE de ce jalon, parce
  // que std::vector est le réflexe et que le deque a l'air d'une coquetterie.
  // Cas : web_dom_a_text_view_survives_ten_thousand_insertions (sous ASan).
  std::deque<Slot> slots_;
  std::vector<uint32_t> free_;
  std::unordered_map<std::string, NodeId> ids_;
  Url base_;
  NodeId root_;
  NodeId doctype_ = kNullNode;
  std::string doctype_public_, doctype_system_;
  size_t live_ = 0;

  [[nodiscard]] const Slot* at(NodeId n) const;
  [[nodiscard]] Slot* at(NodeId n);
  [[nodiscard]] NodeId child_named(NodeId parent, std::string_view name) const;
};

}  // namespace sshos::web::dom
```

`src/web/dom/document.cpp` :

```cpp
#include "web/dom/document.hpp"

#include <utility>

namespace sshos::web::dom {

Document::Document() : Document(Url{}) {}

Document::Document(Url base) : base_(std::move(base)) {
  // LE CRÉNEAU 0 EST LE NŒUD Document, ET IL EST VIVANT DÈS LA CONSTRUCTION :
  // sans lui, root() rendrait une poignée morte et le constructeur d'arbre
  // n'aurait aucun point d'accrochage. gen = 1, jamais 0.
  Slot s;
  s.kind = NodeKind::Document;
  s.gen = 1;
  s.alive = true;
  slots_.push_back(std::move(s));
  root_ = NodeId{0, 1};
  live_ = 1;
}

bool Document::alive(NodeId n) const {
  if (n.gen == 0 || n.index >= slots_.size()) return false;
  const Slot& s = slots_[n.index];
  return s.alive && s.gen == n.gen;
}

const Document::Slot* Document::at(NodeId n) const {
  return alive(n) ? &slots_[n.index] : nullptr;
}

Document::Slot* Document::at(NodeId n) {
  return alive(n) ? &slots_[n.index] : nullptr;
}

std::optional<NodeKind> Document::kind(NodeId n) const {
  const Slot* s = at(n);
  return s ? std::optional<NodeKind>(s->kind) : std::nullopt;
}

std::optional<NodeId> Document::parent(NodeId n) const {
  const Slot* s = at(n);
  if (s == nullptr || !s->parent.valid()) return std::nullopt;
  return s->parent;
}

std::optional<NodeId> Document::first_child(NodeId n) const {
  const Slot* s = at(n);
  if (s == nullptr || !s->first.valid()) return std::nullopt;
  return s->first;
}

std::optional<NodeId> Document::next_sibling(NodeId n) const {
  const Slot* s = at(n);
  if (s == nullptr || !s->next.valid()) return std::nullopt;
  return s->next;
}

std::optional<std::string_view> Document::local_name(NodeId n) const {
  const Slot* s = at(n);
  if (s == nullptr) return std::nullopt;
  return std::string_view(s->name);
}

std::optional<std::string_view> Document::data(NodeId n) const {
  const Slot* s = at(n);
  if (s == nullptr) return std::nullopt;
  return std::string_view(s->data);
}

std::optional<std::string_view> Document::attr(NodeId n, std::string_view name) const {
  const Slot* s = at(n);
  if (s == nullptr) return std::nullopt;
  for (const Attr& a : s->attrs) {
    if (a.name == name) return std::string_view(a.value);
  }
  return std::nullopt;
}

std::optional<SourceSpan> Document::span(NodeId n) const {
  const Slot* s = at(n);
  return s ? std::optional<SourceSpan>(s->span) : std::nullopt;
}

NodeId Document::child_named(NodeId parent, std::string_view name) const {
  const Slot* p = at(parent);
  if (p == nullptr) return kNullNode;
  for (NodeId c = p->first; c.valid(); c = slots_[c.index].next) {
    const Slot& s = slots_[c.index];
    if (s.kind == NodeKind::Element && s.name == name) return c;
  }
  return kNullNode;
}

NodeId Document::head() const { return child_named(child_named(root_, "html"), "head"); }
NodeId Document::body() const { return child_named(child_named(root_, "html"), "body"); }

NodeId Document::element_by_id(std::string_view id) const {
  const auto it = ids_.find(std::string(id));
  if (it == ids_.end() || !alive(it->second)) return kNullNode;
  return it->second;
}

std::string_view Document::title() const {
  const NodeId t = child_named(head(), "title");
  const Slot* s = at(t);
  if (s == nullptr) return {};
  for (NodeId c = s->first; c.valid(); c = slots_[c.index].next) {
    if (slots_[c.index].kind == NodeKind::Text) return std::string_view(slots_[c.index].data);
  }
  return {};
}

std::optional<NodeId> Document::doctype() const {
  if (!alive(doctype_)) return std::nullopt;
  return doctype_;
}

std::optional<std::string_view> Document::doctype_public_id() const {
  if (!alive(doctype_)) return std::nullopt;
  return std::string_view(doctype_public_);
}

std::optional<std::string_view> Document::doctype_system_id() const {
  if (!alive(doctype_)) return std::nullopt;
  return std::string_view(doctype_system_);
}

}  // namespace sshos::web::dom
```

`src/web/dom/mutation.hpp` — **la version de cette tâche**, sans `touch()` :

```cpp
#pragma once

#include <string_view>

#include "web/dom/document.hpp"
#include "web/dom/node.hpp"

namespace sshos::web::dom {

// LA PORTE UNIQUE DU DOM. Le constructeur d'arbre de web/html (J2) et web/bind
// (J3) n'ont AUCUN autre verbe.
// NI COPIABLE NI DÉPLAÇABLE : une seconde Mutation ne serait pas FAUSSE
// (l'état vit dans le Document), mais elle rendrait impossible de dire, en
// lisant un constructeur, QUI a le droit d'écrire.
//
// ⚠️ IL MANQUE `touch()` À CETTE TÂCHE, ET C'EST DÉLIBÉRÉ : la marque de
// saleté est la TÂCHE 7, avec son oracle scolaire (O4). La phrase « chaque
// méthode se termine par touch() : c'est parce qu'il n'y a qu'une porte qu'on
// ne peut pas en oublier une » sera vraie à la tâche 7 ; elle ne l'est pas
// encore, et l'écrire ici serait mentir. ⚠️ LA TÂCHE 7 DOIT REVENIR SUR
// CHACUNE DES ONZE MÉTHODES DE CE FICHIER.
class Mutation {
 public:
  explicit Mutation(Document& doc) : doc_(doc) {}
  Mutation(const Mutation&) = delete;
  Mutation& operator=(const Mutation&) = delete;

  // ---- CRÉATION. Nœud DÉTACHÉ. Rendent kNullNode si kMaxNodes est atteint :
  // JAMAIS une exception, JAMAIS un abort. Le moteur digère des octets venus
  // d'Internet ; une limite de ressource est un REFUS, pas une mort.
  [[nodiscard]] NodeId create_element(std::string_view local_name, SourceSpan span);
  [[nodiscard]] NodeId create_text(std::string_view data, SourceSpan span);
  [[nodiscard]] NodeId create_comment(std::string_view data, SourceSpan span);
  [[nodiscard]] NodeId create_doctype(std::string_view name, std::string_view public_id,
                                      std::string_view system_id, SourceSpan span);

  // ---- STRUCTURE : UNE SEULE PRIMITIVE D'INSERTION, et c'est délibéré.
  // appendChild, insertBefore et replaceChild du DOM sont TOUTES celle-ci ;
  // `before == kNullNode` = en dernier.
  //
  // Rend FAUX, sans rien faire, sur : poignée morte (kNullNode compris),
  // `child` ancêtre de `parent` ou `parent` lui-même, `before` qui n'est pas
  // enfant de `parent`, `parent` ni Document ni Element. Détache d'abord
  // `child` de son parent actuel s'il en a un.
  //
  // ⚠️ LE REFUS DE kNullNode N'EST PAS DE LA DÉFENSE, C'EST LE CONTRAT. Le
  // constructeur d'arbre ne teste PAS les retours de create_*() : il enchaîne.
  // Au plafond de nœuds, create_element() rend kNullNode, insert_before() le
  // refuse, et tout le sous-arbre qui en dépend devient une suite de
  // non-opérations -- l'analyse se termine PROPREMENT sur un document TRONQUÉ
  // au lieu de planter.
  [[nodiscard]] bool insert_before(NodeId parent, NodeId child, NodeId before);

  // DÉTACHE. Le nœud et son sous-arbre restent VIVANTS (poignées valides) tant
  // qu'ils sont référencés -- c'est la sémantique du DOM.
  // ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est le REDÉMARRAGE
  // D'ENCODAGE, tâche 3 (via clear_children). CE COMMENTAIRE DOIT ÊTRE RETIRÉ
  // à la tâche 3.
  [[nodiscard]] bool remove(NodeId child);

  // ---- ATTRIBUTS. Écrase si le nom existe, ajoute sinon, ORDRE D'INSERTION
  // CONSERVÉ. SEUL ÉCRIVAIN de la table d'identifiants (element_by_id) :
  // premier arrivé gagne, ce qui, en analyse par ajout seul, EST l'ordre
  // d'arbre.
  [[nodiscard]] bool set_attr(NodeId elem, std::string_view name, std::string_view value);

  // ---- TEXTE. LE CAS CHAUD DU TOKENISEUR : les caractères arrivent UN PAR
  // JETON et le constructeur d'arbre les colle au dernier nœud Text plutôt que
  // d'en créer un par point de code. `span.end` est ÉTENDU -- c'est ce qui
  // garde text_in_range() exact sur un texte produit par mille jetons.
  [[nodiscard]] bool append_data(NodeId text_node, std::string_view data, SourceSpan span);

  // ⚠️ ORPHELINE DÉCLARÉE N° 5 DU §15.1, ET ELLE EST EN CHAÎNE : son appelant
  // est DomHost::set_property(n, "textContent"), lui-même éteint jusqu'au J3.
  // Le constructeur d'arbre n'utilise qu'append_data(). Sans elle, DomHost
  // n'aura AUCUNE propriété écrivable, `NotWritable` ne sera jamais rendu, et
  // la propriété fuzzée n° 2 d'O5 ne discriminera plus rien. CE COMMENTAIRE
  // DOIT ÊTRE RETIRÉ à la tâche 10.
  [[nodiscard]] bool set_data(NodeId node, std::string_view data, SourceSpan span);

  // ---- DESTRUCTION EN MASSE, ÉCRITE EN TERMES DE remove().
  // ⚠️ ORPHELINE DÉCLARÉE : appelant de production à la tâche 3 (redémarrage
  // d'encodage, mut_.clear_children(doc_.root())). RETIRER CE COMMENTAIRE ALORS.
  void clear_children(NodeId parent);

  // ---- DESTRUCTION DÉFINITIVE : libère le créneau et INCRÉMENTE `gen` (en
  // sautant zéro). C'est elle, et elle seule, qui donne son sens à NodeId::gen.
  // ⚠️ ORPHELINE DÉCLARÉE N° 6 DU §15.1 : son appelant est le ramasse-miettes
  // de web/bind, J3. Sans elle, `gen` ne dépasse jamais 1 et le rejet de
  // poignée périmée n'est JAMAIS exercé -- le J3 découvrirait le pire mode
  // d'échec du DOM en production plutôt qu'au fuzz. CE COMMENTAIRE DOIT ÊTRE
  // RETIRÉ le jour où web/bind l'appelle.
  [[nodiscard]] bool destroy(NodeId node);

 private:
  [[nodiscard]] NodeId alloc(NodeKind k, SourceSpan span);
  void detach(NodeId child);
  [[nodiscard]] bool is_ancestor_or_self(NodeId maybe_ancestor, NodeId n) const;

  Document& doc_;
};

}  // namespace sshos::web::dom
```

`src/web/dom/mutation.cpp` :

```cpp
#include "web/dom/mutation.hpp"

#include <string>

namespace sshos::web::dom {

NodeId Mutation::alloc(NodeKind k, SourceSpan span) {
  if (doc_.live_ >= Document::kMaxNodes) return kNullNode;

  uint32_t index = 0;
  if (!doc_.free_.empty()) {
    index = doc_.free_.back();
    doc_.free_.pop_back();
  } else {
    index = static_cast<uint32_t>(doc_.slots_.size());
    doc_.slots_.push_back(Document::Slot{});
  }

  Document::Slot& s = doc_.slots_[index];
  // ⚠️ LA GÉNÉRATION NE REPART PAS DE ZÉRO SUR UN CRÉNEAU RECYCLÉ : destroy()
  // l'a déjà incrémentée. Ici on remet seulement le reste à neuf, et on saute
  // zéro si le compteur a rebouclé -- une gen nulle rendrait valid() faux sur
  // un nœud VIVANT, c'est-à-dire un nœud invisible à tout le moteur.
  if (s.gen == 0) s.gen = 1;
  s.kind = k;
  s.alive = true;
  s.parent = s.first = s.last = s.prev = s.next = kNullNode;
  s.name.clear();
  s.data.clear();
  s.attrs.clear();
  s.span = span;
  ++doc_.live_;
  return NodeId{index, s.gen};
}

NodeId Mutation::create_element(std::string_view local_name, SourceSpan span) {
  const NodeId n = alloc(NodeKind::Element, span);
  if (Document::Slot* s = doc_.at(n)) s->name.assign(local_name);
  return n;
}

NodeId Mutation::create_text(std::string_view data, SourceSpan span) {
  const NodeId n = alloc(NodeKind::Text, span);
  if (Document::Slot* s = doc_.at(n)) s->data.assign(data);
  return n;
}

NodeId Mutation::create_comment(std::string_view data, SourceSpan span) {
  const NodeId n = alloc(NodeKind::Comment, span);
  if (Document::Slot* s = doc_.at(n)) s->data.assign(data);
  return n;
}

NodeId Mutation::create_doctype(std::string_view name, std::string_view public_id,
                                std::string_view system_id, SourceSpan span) {
  const NodeId n = alloc(NodeKind::DocumentType, span);
  Document::Slot* s = doc_.at(n);
  if (s == nullptr) return n;
  s->name.assign(name);
  // LE DOCTYPE EST UNIQUE DANS UN DOCUMENT : le premier posé gagne, comme la
  // table d'identifiants. Les deux identifiants exotiques vivent SUR LE
  // DOCUMENT et non dans le créneau : deux std::string par nœud pour un nœud
  // par document seraient 16 Mio au plafond, pour rien.
  if (!doc_.alive(doc_.doctype_)) {
    doc_.doctype_ = n;
    doc_.doctype_public_.assign(public_id);
    doc_.doctype_system_.assign(system_id);
  }
  return n;
}

bool Mutation::is_ancestor_or_self(NodeId maybe_ancestor, NodeId n) const {
  for (NodeId a = n; a.valid(); a = doc_.slots_[a.index].parent) {
    if (a == maybe_ancestor) return true;
  }
  return false;
}

void Mutation::detach(NodeId child) {
  Document::Slot* c = doc_.at(child);
  if (c == nullptr || !c->parent.valid()) return;
  Document::Slot* p = doc_.at(c->parent);
  if (p == nullptr) {
    c->parent = kNullNode;
    return;
  }
  if (c->prev.valid()) {
    doc_.slots_[c->prev.index].next = c->next;
  } else {
    p->first = c->next;
  }
  if (c->next.valid()) {
    doc_.slots_[c->next.index].prev = c->prev;
  } else {
    p->last = c->prev;
  }
  c->prev = c->next = c->parent = kNullNode;
}

bool Mutation::insert_before(NodeId parent, NodeId child, NodeId before) {
  if (!doc_.alive(parent) || !doc_.alive(child)) return false;
  const NodeKind pk = doc_.slots_[parent.index].kind;
  if (pk != NodeKind::Document && pk != NodeKind::Element) return false;
  // LE CYCLE : `child` ancêtre de `parent`, ou `parent` lui-même.
  if (is_ancestor_or_self(child, parent)) return false;
  if (before.valid()) {
    if (!doc_.alive(before) || doc_.slots_[before.index].parent != parent) return false;
  }

  detach(child);
  Document::Slot& c = doc_.slots_[child.index];
  Document::Slot& p = doc_.slots_[parent.index];
  c.parent = parent;
  if (before.valid()) {
    Document::Slot& b = doc_.slots_[before.index];
    c.prev = b.prev;
    c.next = before;
    if (b.prev.valid()) {
      doc_.slots_[b.prev.index].next = child;
    } else {
      p.first = child;
    }
    b.prev = child;
  } else {
    c.prev = p.last;
    c.next = kNullNode;
    if (p.last.valid()) {
      doc_.slots_[p.last.index].next = child;
    } else {
      p.first = child;
    }
    p.last = child;
  }
  return true;
}

bool Mutation::remove(NodeId child) {
  if (!doc_.alive(child)) return false;
  if (!doc_.slots_[child.index].parent.valid()) return false;
  detach(child);
  return true;
}

bool Mutation::set_attr(NodeId elem, std::string_view name, std::string_view value) {
  Document::Slot* s = doc_.at(elem);
  if (s == nullptr || s->kind != NodeKind::Element) return false;
  bool ecrase = false;
  for (Attr& a : s->attrs) {
    if (a.name == name) {
      a.value.assign(value);
      ecrase = true;
      break;
    }
  }
  if (!ecrase) s->attrs.push_back(Attr{std::string(name), std::string(value)});
  // PREMIER ARRIVÉ GAGNE : en analyse par ajout seul, c'est l'ordre d'arbre.
  if (name == "id") doc_.ids_.emplace(std::string(value), elem);
  return true;
}

bool Mutation::append_data(NodeId text_node, std::string_view data, SourceSpan span) {
  Document::Slot* s = doc_.at(text_node);
  if (s == nullptr) return false;
  if (s->kind != NodeKind::Text && s->kind != NodeKind::Comment) return false;
  s->data.append(data);
  // L'ÉTENDUE S'ÉTEND, elle ne se remplace pas : c'est ce qui garde
  // text_in_range() exact sur un texte produit par mille jetons.
  if (s->data.size() == data.size()) s->span.begin = span.begin;
  if (span.end > s->span.end) s->span.end = span.end;
  return true;
}

bool Mutation::set_data(NodeId node, std::string_view data, SourceSpan span) {
  Document::Slot* s = doc_.at(node);
  if (s == nullptr) return false;
  if (s->kind != NodeKind::Text && s->kind != NodeKind::Comment) return false;
  s->data.assign(data);
  s->span = span;
  return true;
}

void Mutation::clear_children(NodeId parent) {
  const Document::Slot* p = doc_.at(parent);
  if (p == nullptr) return;
  while (true) {
    const Document::Slot* q = doc_.at(parent);
    if (q == nullptr || !q->first.valid()) return;
    if (!remove(q->first)) return;  // ne jamais boucler sur un refus
  }
}

bool Mutation::destroy(NodeId node) {
  if (!doc_.alive(node)) return false;
  if (node == doc_.root_) return false;  // le Document lui-même ne se détruit pas
  detach(node);
  Document::Slot& s = doc_.slots_[node.index];
  // LES ENFANTS SURVIVENT, DÉTACHÉS : c'est la sémantique du DOM, et c'est ce
  // qui permettra au J3 qu'un script garde une référence sur un sous-arbre
  // dont le parent vient de disparaître.
  while (s.first.valid()) detach(s.first);
  for (const Attr& a : s.attrs) {
    if (a.name == "id") {
      const auto it = doc_.ids_.find(a.value);
      if (it != doc_.ids_.end() && it->second == node) doc_.ids_.erase(it);
    }
  }
  s.alive = false;
  s.name.clear();
  s.data.clear();
  s.attrs.clear();
  // LE REBOUCLAGE SAUTE ZÉRO : une gen nulle rendrait valid() faux sur un nœud
  // vivant, donc invisible à tout le moteur.
  ++s.gen;
  if (s.gen == 0) s.gen = 1;
  doc_.free_.push_back(node.index);
  --doc_.live_;
  return true;
}

}  // namespace sshos::web::dom
```

- [ ] **Étape 4 : le relancer et constater le succès**

`cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_dom_`
Les trois cas passent. Vérifier aussi `python3 tools/couches.py --strict` : `web/dom` n'inclut
que `web/url`, l'arête est autorisée.

- [ ] **Étape 5 : commiter**

```bash
git add src/web/dom/node.hpp src/web/dom/document.hpp src/web/dom/document.cpp \
        src/web/dom/mutation.hpp src/web/dom/mutation.cpp tests/test_web_dom.cpp && \
git commit -m "feat(dom): l'arene a poignees, et la porte unique d'ecriture"
```

---

### 2.2 — Les cinq refus, les attributs, le texte collé, et le détachement

- [ ] **Étape 6 : écrire le test qui échoue**

Ajouter à `tests/test_web_dom.cpp`.

```cpp
TEST(web_dom_insert_before_refuses_the_five_cases) {
  Document d;
  Mutation m(d);
  const NodeId root = d.root();
  const NodeId html = m.create_element("html", SourceSpan{});
  const NodeId p = m.create_element("p", SourceSpan{});
  const NodeId t = m.create_text("x", SourceSpan{});
  const NodeId autre = m.create_element("div", SourceSpan{});
  CHECK(m.insert_before(root, html, kNullNode));
  CHECK(m.insert_before(html, p, kNullNode));
  CHECK(m.insert_before(p, t, kNullNode));

  // 1. POIGNÉE MORTE, kNullNode COMPRIS. C'est le contrat que le constructeur
  //    d'arbre exploite : il n'examine JAMAIS le retour de create_*().
  CHECK(!m.insert_before(root, kNullNode, kNullNode));
  CHECK(!m.insert_before(kNullNode, html, kNullNode));
  // 2. `child` ANCÊTRE de `parent`.
  CHECK(!m.insert_before(p, html, kNullNode));
  // 3. `parent` LUI-MÊME.
  CHECK(!m.insert_before(p, p, kNullNode));
  // 4. `before` QUI N'EST PAS ENFANT DE `parent`.
  CHECK(!m.insert_before(html, autre, t));
  // 5. `parent` NI Document NI Element -- ici un nœud Text.
  CHECK(!m.insert_before(t, autre, kNullNode));

  // AUCUN DES CINQ REFUS N'A RIEN CHANGÉ : c'est la moitié de l'assertion que
  // les plans oublient, et c'est celle qui attrape un refus qui a d'abord
  // détaché puis renoncé.
  CHECK_EQ(serialize_tree(d, root), std::string("#document(<html>(<p>(\"x\")))"));
  CHECK(!d.parent(autre).has_value());
  CHECK(d.alive(autre));
}

TEST(web_dom_attributes_keep_their_document_order_and_the_first_id_wins) {
  Document d;
  Mutation m(d);
  const NodeId a = m.create_element("a", SourceSpan{});
  CHECK(m.insert_before(d.root(), a, kNullNode));
  CHECK(m.set_attr(a, "href", "/un"));
  CHECK(m.set_attr(a, "id", "cible"));
  CHECK(m.set_attr(a, "class", "lien"));
  CHECK(m.set_attr(a, "href", "/deux"));   // ÉCRASE, ne réordonne pas

  CHECK_EQ(std::string(*d.attr(a, "href")), std::string("/deux"));
  CHECK_EQ(std::string(*d.attr(a, "class")), std::string("lien"));
  CHECK(!d.attr(a, "target").has_value());
  CHECK(d.element_by_id("cible") == a);
  CHECK(d.element_by_id("inconnu") == kNullNode);

  // PREMIER ARRIVÉ GAGNE : un second élément portant le MÊME id ne remplace
  // pas le premier. En analyse par ajout seul, c'est l'ordre d'arbre.
  const NodeId b = m.create_element("b", SourceSpan{});
  CHECK(m.insert_before(d.root(), b, kNullNode));
  CHECK(m.set_attr(b, "id", "cible"));
  CHECK(d.element_by_id("cible") == a);

  // UN ATTRIBUT NE SE POSE PAS SUR UN NŒUD TEXTE.
  const NodeId t = m.create_text("x", SourceSpan{});
  CHECK(!m.set_attr(t, "id", "non"));
}

TEST(web_dom_append_data_extends_the_span_and_never_moves_its_start) {
  Document d;
  Mutation m(d);
  const NodeId t = m.create_text("", SourceSpan{});
  CHECK(m.insert_before(d.root(), t, kNullNode));

  // LE CAS CHAUD DU TOKENISEUR : un point de code par jeton, collés au même
  // nœud Text. Sans l'extension de span.end, text_in_range() rendrait « b »
  // pour la plage [10,13) au lieu de « bon ».
  CHECK(m.append_data(t, "b", SourceSpan{10, 11}));
  CHECK(m.append_data(t, "o", SourceSpan{11, 12}));
  CHECK(m.append_data(t, "n", SourceSpan{12, 13}));
  CHECK_EQ(std::string(*d.data(t)), std::string("bon"));
  CHECK(*d.span(t) == (SourceSpan{10, 13}));

  // set_data() REMPLACE, étendue comprise -- l'orpheline n° 5, exercée ici et
  // nulle part ailleurs avant la tâche 10.
  CHECK(m.set_data(t, "autre", SourceSpan{40, 45}));
  CHECK_EQ(std::string(*d.data(t)), std::string("autre"));
  CHECK(*d.span(t) == (SourceSpan{40, 45}));

  const NodeId e = m.create_element("p", SourceSpan{});
  CHECK(!m.append_data(e, "x", SourceSpan{}));   // pas de données sur un élément
  CHECK(!m.set_data(e, "x", SourceSpan{}));
}

TEST(web_dom_removing_a_child_detaches_it_and_keeps_it_alive) {
  Document d;
  Mutation m(d);
  const NodeId body = m.create_element("body", SourceSpan{});
  const NodeId p1 = m.create_element("p", SourceSpan{});
  const NodeId p2 = m.create_element("p", SourceSpan{});
  const NodeId t = m.create_text("dedans", SourceSpan{});
  CHECK(m.insert_before(d.root(), body, kNullNode));
  CHECK(m.insert_before(body, p1, kNullNode));
  CHECK(m.insert_before(body, p2, kNullNode));
  CHECK(m.insert_before(p1, t, kNullNode));

  CHECK(m.remove(p1));
  CHECK_EQ(serialize_tree(d, d.root()), std::string("#document(<body>(<p>()))"));
  // LE SOUS-ARBRE RETIRÉ EST DÉTACHÉ, PAS DÉTRUIT : c'est la sémantique du DOM
  // et c'est ce qui permettra au J3 qu'un script garde une référence dessus.
  CHECK(d.alive(p1));
  CHECK(d.alive(t));
  CHECK(*d.parent(t) == p1);
  CHECK(!d.parent(p1).has_value());
  CHECK_EQ(d.node_count_for_tests(), size_t(5));

  CHECK(!m.remove(p1));        // déjà détaché : rien à faire, et il le dit
  CHECK(!m.remove(kNullNode));
  CHECK(!m.remove(d.root()));  // la racine n'a pas de parent

  m.clear_children(body);
  CHECK_EQ(serialize_tree(d, d.root()), std::string("#document(<body>())"));
  CHECK(d.alive(p2));
  m.clear_children(kNullNode);  // ne doit ni planter ni boucler
}
```

- [ ] **Étape 7 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_dom_`
Attendu : les quatre cas neufs ÉCHOUENT sur la garde du cycle — « CHECK(!m.insert_before(p, html, kNullNode)) » —
si `is_ancestor_or_self()` n'a pas été écrite, et sur l'extension d'étendue —
« CHECK(*d.span(t) == (SourceSpan{10, 13})) obtenu = ... » — si `append_data()` remplace au
lieu d'étendre.

- [ ] **Étape 8 : l'implémentation minimale**

Aucune ligne neuve : ces quatre cas exercent le code de 2.1. **C'est le point du cycle** —
si l'un d'eux passe au rouge, c'est que 2.1 a été écrite sans l'une de ses cinq gardes.

**Discrimination, à faire réellement, une garde à la fois** (§16.3 — chacune est retirée dans
l'arbre de travail, la suite relancée **dix fois**, puis la garde remise) :

| Garde retirée dans `mutation.cpp` | Cas qui doit tomber |
|---|---|
| `if (is_ancestor_or_self(child, parent)) return false;` | `web_dom_insert_before_refuses_the_five_cases` |
| `if (!doc_.alive(parent) \|\| !doc_.alive(child)) return false;` | idem |
| `if (pk != NodeKind::Document && pk != NodeKind::Element) return false;` | idem |
| `if (doc_.slots_[before.index].parent != parent) return false;` | idem |
| `if (span.end > s->span.end) s->span.end = span.end;` | `web_dom_append_data_extends_the_span_and_never_moves_its_start` |
| `doc_.ids_.emplace(...)` remplacé par `doc_.ids_[...] = elem` | `web_dom_attributes_keep_their_document_order_and_the_first_id_wins` |

Toute garde de cette table qu'aucun retrait ne fait tomber se **déclare** dans le rapport de
tâche (étape 61), jamais couverte par un cas complaisant.

- [ ] **Étape 9 : le relancer et constater le succès**

`./build-release/termos_tests web_dom_` — sept cas au vert.

- [ ] **Étape 10 : commiter**

```bash
git add tests/test_web_dom.cpp && \
git commit -m "test(dom): les cinq refus, l'ordre des attributs, l'etendue qui s'etend"
```

---

### 2.3 — La génération : ce qui donne son sens à `NodeId::gen`

- [ ] **Étape 11 : écrire le test qui échoue**

Ajouter à `tests/test_web_dom.cpp`. ⚠️ **Ces deux cas doivent être écrits AVANT la première
réutilisation de créneau** (§16.4) : ils tournent sous ASan, et la campagne de mutation, qui
ne compile qu'en Release, ne verra **jamais** les défauts de mémoire des poignées.

```cpp
TEST(web_dom_a_stale_handle_never_resolves_to_a_recycled_node) {
  Document d;
  Mutation m(d);
  const NodeId premier = m.create_element("p", SourceSpan{1, 2});
  CHECK(m.insert_before(d.root(), premier, kNullNode));
  CHECK(m.set_attr(premier, "id", "cible"));
  CHECK_EQ(premier.gen, uint32_t(1));

  CHECK(m.destroy(premier));
  CHECK(!d.alive(premier));
  CHECK(!d.kind(premier).has_value());
  CHECK(d.element_by_id("cible") == kNullNode);   // la table oublie le mort
  CHECK_EQ(serialize_tree(d, d.root()), std::string("#document()"));
  CHECK(!m.destroy(premier));                       // deux fois : refusé

  // LE CRÉNEAU EST RECYCLÉ, ET C'EST LE SEUL MOMENT DE TOUT LE JALON OÙ IL
  // L'EST. Sans la génération, `premier` désignerait maintenant `second` :
  // une poignée VALIDE ET FAUSSE, que ni le compilateur, ni ASan, ni aucun
  // test structurel ne verrait.
  const NodeId second = m.create_element("div", SourceSpan{7, 8});
  CHECK_EQ(second.index, premier.index);
  CHECK(second.gen != premier.gen);
  CHECK(d.alive(second));
  CHECK(!d.alive(premier));
  CHECK(!d.local_name(premier).has_value());
  CHECK_EQ(std::string(*d.local_name(second)), std::string("div"));
  CHECK(!m.insert_before(d.root(), premier, kNullNode));
  CHECK(!m.set_attr(premier, "id", "encore"));
  CHECK(!m.append_data(premier, "x", SourceSpan{}));
}

TEST(web_dom_destroying_a_parent_leaves_its_children_alive_and_detached) {
  Document d;
  Mutation m(d);
  const NodeId p = m.create_element("p", SourceSpan{});
  const NodeId t = m.create_text("survivant", SourceSpan{3, 12});
  CHECK(m.insert_before(d.root(), p, kNullNode));
  CHECK(m.insert_before(p, t, kNullNode));
  CHECK(m.destroy(p));
  CHECK(!d.alive(p));
  CHECK(d.alive(t));
  CHECK(!d.parent(t).has_value());
  CHECK_EQ(std::string(*d.data(t)), std::string("survivant"));
  CHECK_EQ(d.node_count_for_tests(), size_t(2));   // la racine et le texte
}

TEST(web_dom_a_text_view_survives_ten_thousand_insertions) {
  // ⚠️ CE CAS EXISTE POUR LE std::deque, ET POUR RIEN D'AUTRE. Avec un
  // std::vector<Slot>, la réallocation déplace le créneau, la chaîne SSO
  // voyage avec lui, et `vue` PEND : rien en Release, un crash ASan ici. Ne
  // JAMAIS le convertir en comparaison de std::string -- ce serait exactement
  // le test complaisant qui laisse passer le défaut qu'il prétend couvrir.
  Document d;
  Mutation m(d);
  const NodeId t = m.create_text("ancre", SourceSpan{0, 5});
  CHECK(m.insert_before(d.root(), t, kNullNode));
  const std::string_view vue = *d.data(t);
  const NodeId body = m.create_element("body", SourceSpan{});
  CHECK(m.insert_before(d.root(), body, kNullNode));
  for (int i = 0; i < 10000; ++i) {
    const NodeId n = m.create_element("b", SourceSpan{});
    CHECK(m.insert_before(body, n, kNullNode));
  }
  CHECK_EQ(vue, std::string_view("ancre"));
  CHECK_EQ(d.node_count_for_tests(), size_t(10003));
}

TEST(web_dom_the_node_ceiling_turns_creation_into_a_refusal) {
  // ⚠️ CE CAS ALLOUE ~1 048 576 CRÉNEAUX. Mesurer sa durée et sa mémoire à
  // l'étape 14 ; si elle dépasse le délai du harnais (TERMOS_TEST_TIMEOUT_MS)
  // ou l'enveloppe d'ASan, LE RAPPORTER dans le rapport de tâche -- jamais
  // abaisser la garde ni retirer le cas.
  Document d;
  Mutation m(d);
  const NodeId body = m.create_element("body", SourceSpan{});
  CHECK(m.insert_before(d.root(), body, kNullNode));
  NodeId dernier = kNullNode;
  while (d.node_count_for_tests() < Document::kMaxNodes) {
    dernier = m.create_text("", SourceSpan{});
    if (!dernier.valid()) break;
  }
  CHECK_EQ(d.node_count_for_tests(), Document::kMaxNodes);

  // AU PLAFOND : create_* rend kNullNode, insert_before le REFUSE, et le
  // sous-arbre devient une suite de non-opérations. L'analyse se termine
  // PROPREMENT sur un document tronqué au lieu de planter -- et c'est ce qui
  // donne à Document::alive() son producteur de « faux » RÉEL au J2.
  const NodeId refuse = m.create_element("p", SourceSpan{});
  CHECK(refuse == kNullNode);
  CHECK(!m.insert_before(body, refuse, kNullNode));
  CHECK(!m.set_attr(refuse, "id", "x"));
  CHECK_EQ(d.node_count_for_tests(), Document::kMaxNodes);
}
```

- [ ] **Étape 12 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_dom_`
Attendu : ÉCHEC « CHECK(second.gen != premier.gen) » si `destroy()` n'incrémente pas `gen`, et
« CHECK(refuse == kNullNode) » si `alloc()` ne consulte pas `kMaxNodes`.

- [ ] **Étape 13 : l'implémentation minimale**

Aucune ligne neuve non plus : `destroy()`, le recyclage par `free_` et le plafond de `alloc()`
sont écrits en 2.1. **Discrimination**, chacune vérifiée en retirant réellement la ligne :

| Ligne retirée | Cas qui doit tomber |
|---|---|
| `++s.gen;` dans `destroy()` | `web_dom_a_stale_handle_never_resolves_to_a_recycled_node` |
| `if (s.gen == 0) s.gen = 1;` (les deux occurrences) | **aucun** au J2 — il faut 2³² destructions du même créneau. **Garde NON DISCRIMINÉE, à déclarer telle** au rapport de tâche : le seul filet est la lecture, et la fermer coûte une ligne |
| `if (doc_.live_ >= Document::kMaxNodes) return kNullNode;` | `web_dom_the_node_ceiling_turns_creation_into_a_refusal` |
| `std::deque` → `std::vector` dans `document.hpp` | `web_dom_a_text_view_survives_ten_thousand_insertions`, **sous ASan uniquement** — le vérifier dans la build ASan, jamais en Release |

- [ ] **Étape 14 : le relancer et constater le succès**

En Release **puis sous ASan/UBSan** : `./build-release/termos_tests web_dom_` et la même chose
dans la build sanitisée. Relever la durée du cas du plafond, à reporter à l'étape 61.

- [ ] **Étape 15 : commiter**

```bash
git add tests/test_web_dom.cpp && \
git commit -m "test(dom): la generation, le creneau recycle et le plafond de noeuds"
```

---

### 2.4 — `web/text` : un décodeur qu'on peut couper en deux

- [ ] **Étape 16 : écrire le test qui échoue**

Créer `tests/test_web_text.cpp`.

```cpp
#include "web/text/decoder.hpp"

#include <string>

#include "harness.hpp"
#include "web/text/encoding.hpp"

using namespace sshos::web::text;

TEST(web_text_decoder_holds_back_a_sequence_cut_at_every_byte) {
  // « é » = C3 A9, « € » = E2 82 AC, « 𝄞 » = F0 9D 84 9E. LE CAS QUI DÉCIDE DE
  // TOUT LE FICHIER : HtmlPage alimente l'analyseur par tranches de 512 octets
  // (§7.6), et une séquence de trois octets tombe à cheval sur une frontière
  // dès la première page accentuée. Un décodeur sans état la rendrait
  // U+FFFD U+FFFD -- silencieusement, et SEULEMENT sur certaines découpes,
  // donc de façon irreproductible.
  const std::string source = "a\xC3\xA9\xE2\x82\xAC\xF0\x9D\x84\x9E z";
  for (size_t coupe = 0; coupe <= source.size(); ++coupe) {
    Decoder d(Encoding::Utf8);
    std::string sortie = d.decode(std::string_view(source).substr(0, coupe));
    sortie += d.decode(std::string_view(source).substr(coupe));
    sortie += d.finish();
    CHECK_EQ(sortie, source);
  }

  // ET OCTET PAR OCTET : la découpe la plus hostile des trois axes d'O1.
  Decoder d(Encoding::Utf8);
  std::string sortie;
  for (char c : source) sortie += d.decode(std::string_view(&c, 1));
  sortie += d.finish();
  CHECK_EQ(sortie, source);
  CHECK(d.encoding() == Encoding::Utf8);
}

TEST(web_text_decoder_replaces_a_malformed_sequence_without_refusing) {
  // UNE PAGE À DEMI LISIBLE BAT UNE PAGE ABSENTE : jamais un refus, jamais une
  // exception, un U+FFFD et on continue.
  Decoder d(Encoding::Utf8);
  const std::string sortie = d.decode(std::string("a\xFFz\xC3(fin"));
  CHECK_EQ(sortie, std::string("a\xEF\xBF\xBDz\xEF\xBF\xBD(fin"));
  CHECK_EQ(d.finish(), std::string(""));
}

TEST(web_text_decoder_finish_flushes_a_truncated_tail) {
  // ⚠️ LE CAS QUI DISCRIMINE LA RETENUE : une queue RETENUE que personne ne
  // vide serait du texte PERDU en silence -- le dernier caractère d'une page
  // tronquée, invisible parce que la page l'est déjà.
  Decoder d(Encoding::Utf8);
  CHECK_EQ(d.decode(std::string("ok\xE2\x82")), std::string("ok"));
  CHECK_EQ(d.finish(), std::string("\xEF\xBF\xBD"));
  CHECK_EQ(d.finish(), std::string(""));   // idempotent : rien ne reste

  // ET LA QUEUE QUI N'EST PAS RETENABLE EST TRAITÉE TOUT DE SUITE : « E2 41 »
  // n'est plus complétable, donc le 'A' ne doit PAS attendre finish(). Une
  // retenue naïve (« il manque des octets, je garde tout ») l'aurait avalé.
  Decoder e(Encoding::Utf8);
  CHECK_EQ(e.decode(std::string("\xE2\x41")), std::string("\xEF\xBF\xBD" "A"));
  CHECK_EQ(e.finish(), std::string(""));
}
```

- [ ] **Étape 17 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_text_`
Attendu : ÉCHEC de compilation — « fatal error: web/text/decoder.hpp: No such file or directory ».

- [ ] **Étape 18 : l'implémentation minimale**

`src/web/text/encoding.hpp` :

```cpp
#pragma once

#include <cstdint>

namespace sshos::web::text {

// ⚠️ UN SEUL ÉNUMÉRATEUR À CETTE TÂCHE, ET C'EST LA DOCTRINE DU DÉPÔT, PAS UNE
// AMPUTATION. `Windows1252` arrive à la TÂCHE 3, AVEC sa branche de decode(),
// son producteur (encoding_from_label) et ses cas -- un énumérateur sans
// producteur est le défaut signature au format énumération, celui qui a fait
// couper `Yield::Suspended` et `HostStatus::NotCallable` (§15.2). Le poser
// aujourd'hui, ce serait une branche que -Wswitch obligerait à écrire et que
// rien n'atteindrait.
//
// ⚠️ ET LA TÂCHE 3 NE DOIT PAS LE RÉDUIRE À « UTF-8 SEUL SUFFIT » : la norme
// Encoding mappe `iso-8859-1`, `latin1`, `us-ascii` et `ascii` sur
// windows-1252, et une page qui déclare l'une des quatre est ORDINAIRE.
enum class Encoding : uint8_t { Utf8 };

}  // namespace sshos::web::text
```

`src/web/text/decoder.hpp` :

```cpp
#pragma once

#include <string>
#include <string_view>

#include "web/text/encoding.hpp"

namespace sshos::web::text {

// REPRENABLE, ET C'EST OBLIGATOIRE, PAS UN LUXE : HtmlPage alimente
// l'analyseur par TRANCHES de kFeedSlice octets (§7.6), et une séquence UTF-8
// de trois octets tombe à cheval sur une frontière de tranche dès la première
// page accentuée. Un décodeur sans état la rendrait U+FFFD U+FFFD --
// silencieusement, et seulement sur certaines découpes, donc de façon
// irreproductible.
//
// ⚠️ web/text EST UNE FEUILLE : ce fichier n'inclut RIEN de web/ hors
// web/text. Il ne connaît ni arbre, ni analyseur, ni protocole.
class Decoder {
 public:
  explicit Decoder(Encoding e) : enc_(e) {}

  [[nodiscard]] Encoding encoding() const { return enc_; }

  // Décode ce qu'il peut, GARDE la séquence incomplète de fin pour le prochain
  // appel. Une séquence MAL FORMÉE devient U+FFFD, jamais un refus : une page
  // à demi lisible bat une page absente.
  [[nodiscard]] std::string decode(std::string_view bytes);

  // VIDE la séquence incomplète restante en U+FFFD, et se laisse rappeler sans
  // rien produire. APPELANT DE PRODUCTION : HtmlPage::layout(), juste avant
  // HtmlParser::close() (§7.6) -- vivant dès cette tâche.
  [[nodiscard]] std::string finish();

 private:
  Encoding enc_;
  std::string pending_;  // la séquence incomplète retenue entre deux appels
};

}  // namespace sshos::web::text
```

`src/web/text/decoder.cpp` :

```cpp
#include "web/text/decoder.hpp"

#include "common/utf8.hpp"

namespace sshos::web::text {
namespace {

// Longueur NOMINALE d'une séquence d'après son octet de tête. Un octet de
// continuation isolé ou un 0xF8+ vaut 1 : une erreur d'un octet, un U+FFFD.
size_t nominal_length(unsigned char b) {
  if (b < 0x80) return 1;
  if ((b & 0xE0) == 0xC0) return 2;
  if ((b & 0xF0) == 0xE0) return 3;
  if ((b & 0xF8) == 0xF0) return 4;
  return 1;
}

bool is_continuation(unsigned char b) { return (b & 0xC0) == 0x80; }

}  // namespace

std::string Decoder::decode(std::string_view bytes) {
  // LA QUEUE RETENUE EST RECOLLÉE DEVANT, ET UNE SEULE FOIS : la copie coûte
  // au plus trois octets par tranche de kFeedSlice.
  std::string tampon;
  std::string_view src = bytes;
  if (!pending_.empty()) {
    tampon.reserve(pending_.size() + bytes.size());
    tampon = pending_;
    tampon.append(bytes);
    pending_.clear();
    src = tampon;
  }

  std::string out;
  out.reserve(src.size());
  size_t i = 0;
  while (i < src.size()) {
    const auto lead = static_cast<unsigned char>(src[i]);
    const size_t need = nominal_length(lead);
    if (src.size() - i < need) {
      // ⚠️ ON NE RETIENT QUE CE QUI PEUT ENCORE DEVENIR VALIDE. Retenir une
      // queue DÉJÀ fautive (« E2 41 ») ferait disparaître le 'A' : finish()
      // n'émet qu'UN U+FFFD et jetterait le reste. Le défaut serait un
      // caractère perdu en fin de tranche, une fois sur mille tranches.
      bool completable = true;
      for (size_t k = i + 1; k < src.size(); ++k) {
        if (!is_continuation(static_cast<unsigned char>(src[k]))) {
          completable = false;
          break;
        }
      }
      if (completable) {
        pending_.assign(src.substr(i));
        return out;
      }
      out += encode_utf8(0xFFFD);
      ++i;
      continue;
    }
    char32_t cp = 0;
    // utf8_decode() est le décodeur DURCI du dépôt (common/utf8.cpp) : il
    // rejette surrogates, sur-longues et > 10FFFF en rendant U+FFFD, et il ne
    // rend JAMAIS 0. Ne pas en écrire un second ici : il y en a déjà eu deux
    // dans ce dépôt, et c'est l'extraction qui les a réduits à un.
    const size_t used = utf8_decode(src, i, cp);
    out += encode_utf8(cp);
    i += used;
  }
  return out;
}

std::string Decoder::finish() {
  if (pending_.empty()) return {};
  pending_.clear();
  return encode_utf8(0xFFFD);
}

}  // namespace sshos::web::text
```

- [ ] **Étape 19 : le relancer et constater le succès**

`cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_text_`

**Discrimination :** retirer `if (completable)` (retenir toujours) fait tomber
`web_text_decoder_finish_flushes_a_truncated_tail` ; retirer `pending_.clear()` de `decode()`
fait tomber le cas de la coupe à chaque octet ; remplacer `finish()` par un `return {}` fait
tomber le même. Vérifier aussi `nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep web`
— **aucune sortie** : pas un seul constructeur global non trivial sous `src/web/`.

- [ ] **Étape 20 : commiter**

```bash
git add src/web/text/encoding.hpp src/web/text/decoder.hpp src/web/text/decoder.cpp \
        tests/test_web_text.cpp && \
git commit -m "feat(text): un decodeur utf-8 qui survit a une tranche coupee"
```

---

### 2.5 — `InputStream` : le tampon plat, sans point d'insertion

- [ ] **Étape 21 : écrire le test qui échoue**

Créer `tests/test_web_html.cpp`.

```cpp
#include "web/html/input_stream.hpp"

#include <string>

#include "harness.hpp"

using namespace sshos::web::html;

TEST(web_html_input_stream_reads_bytes_and_tracks_the_document_offset) {
  InputStream s;
  s.append("ab");
  CHECK_EQ(s.pos(), size_t(0));
  CHECK_EQ(s.peek(), 'a');
  CHECK_EQ(s.peek(1), 'b');
  CHECK_EQ(s.pos(), size_t(0));   // peek NE CONSOMME PAS
  CHECK_EQ(s.next(), 'a');
  CHECK_EQ(s.pos(), size_t(1));
  s.append("c");                  // ajouter PENDANT la lecture est le cas normal
  CHECK_EQ(s.next(), 'b');
  CHECK_EQ(s.next(), 'c');
  CHECK_EQ(s.pos(), size_t(3));

  // ⚠️ -1 NE VEUT PAS DIRE « fin du document » : il faut lire closed() pour
  // trancher. Un tokeniseur qui ne le fait pas ÉCHOUE TOUTE COMPARAISON
  // MULTI-OCTETS À UNE FRONTIÈRE DE TRANCHE -- LE défaut classique d'un
  // tokeniseur reprenable.
  CHECK_EQ(s.next(), -1);
  CHECK_EQ(s.peek(), -1);
  CHECK(!s.closed());
  s.close();
  CHECK(s.closed());
  CHECK_EQ(s.peek(), -1);
  s.close();                      // idempotent : HtmlPage y passe une seule
  CHECK(s.closed());              // fois, mais rien ne doit dépendre de ça
}

TEST(web_html_input_stream_unconsume_walks_back_and_never_past_zero) {
  InputStream s;
  s.append("<div>");
  CHECK_EQ(s.next(), '<');
  CHECK_EQ(s.next(), 'd');
  s.unconsume(2);                 // « reconsume in state X »
  CHECK_EQ(s.pos(), size_t(0));
  CHECK_EQ(s.next(), '<');
  s.unconsume();                  // par défaut : un seul octet
  CHECK_EQ(s.pos(), size_t(0));
  s.unconsume(999);               // NE PASSE JAMAIS SOUS ZÉRO : un pos_ qui
  CHECK_EQ(s.pos(), size_t(0));   // déborde par le bas indexerait n'importe où
  CHECK_EQ(s.peek(4), '>');
  CHECK_EQ(s.peek(5), -1);
  CHECK_EQ(s.peek(100000), -1);   // ni lecture hors bornes, ni débordement
}
```

- [ ] **Étape 22 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_input_stream`
Attendu : ÉCHEC de compilation — « fatal error: web/html/input_stream.hpp: No such file or directory ».

- [ ] **Étape 23 : l'implémentation minimale**

`src/web/html/input_stream.hpp` :

```cpp
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace sshos::web::html {

// LE FLUX D'ENTRÉE DU TOKENISEUR, ET LE SEUL ÉTAT QUE CELUI-CI EN GARDE : UN
// `size_t`. Jamais un pointeur, jamais un itérateur, jamais un string_view --
// c'est CETTE contrainte, et elle seule, qui rendra document.write() possible
// au J3 sans réécrire les 77 états.
//
// ⚠️ CE FLUX EST DÉJÀ DÉCODÉ (web/text). Une étendue source désigne un
// décalage dans le texte UTF-8 DÉCODÉ, pas dans les octets du réseau. Sur une
// page windows-1252 (tâche 3) les deux diffèrent, et c'est le flux décodé qui
// fait foi, parce que c'est lui que text_in_range() doit rendre à
// l'utilisateur.
//
// ⚠️ IL EST LA SOURCE DE VÉRITÉ UNIQUE DES DÉCALAGES : HtmlPage n'en garde
// AUCUNE seconde copie du texte décodé.
//
// ⚠️ CE QUI MANQUE ICI EST LA TÂCHE 4, ET IL FAUT LE LIRE COMME UN CONTRAT :
// write_at_insertion_point(), push/pop_insertion_point(), has_insertion_point(),
// insert_at(), la COMPACTION (et ses TROIS rebasages : pos_, base_ ET chaque
// entrée de insertion_points_), kMaxWrittenBytes et `written_`. Tant qu'il n'y
// a pas de compaction, `pos()` rend un décalage document PARCE QUE l'indice
// dans le tampon EST le décalage document -- la tâche 4 pose `base_` et cette
// phrase cesse d'être vraie. C'est aussi pourquoi elle porte O1, O2 et O3.
class InputStream {
 public:
  // AJOUTE DES OCTETS À LA FIN. Porte du Loader au J2, du réseau au J5a.
  void append(std::string_view utf8) { buf_.append(utf8); }

  void close() { closed_ = true; }                 // plus rien ne viendra
  [[nodiscard]] bool closed() const { return closed_; }

  [[nodiscard]] int next() {                       // consomme un octet, -1 si épuisé
    if (pos_ >= buf_.size()) return -1;
    return static_cast<unsigned char>(buf_[pos_++]);
  }

  // REGARDE k OCTETS DEVANT SANS CONSOMMER.
  // ⚠️ -1 NE VEUT PAS DIRE « fin du document » : il faut lire closed() pour
  // trancher. Voir l'en-tête du tokeniseur, qui le fait à trois endroits.
  // ⚠️ `pos_ + k` PEUT DÉBORDER si un appelant passe un k absurde :
  // comparer par SOUSTRACTION du côté sûr, jamais par addition.
  // `buf_.size() >= pos_` est un invariant de cette classe (unconsume ne
  // descend pas sous zéro, next() n'avance que sous la borne).
  [[nodiscard]] int peek(size_t k = 0) const {
    if (k >= buf_.size() - pos_) return -1;
    return static_cast<unsigned char>(buf_[pos_ + k]);
  }

  void unconsume(size_t n = 1) { pos_ -= (n < pos_ ? n : pos_); }

  [[nodiscard]] size_t pos() const { return pos_; }  // décalage DOCUMENT

 private:
  std::string buf_;
  size_t pos_ = 0;
  bool closed_ = false;
};

}  // namespace sshos::web::html
```

Il n'y a **pas** de `input_stream.cpp` à cette tâche : tout tient en ligne dans l'en-tête, et
c'est la tâche 4 qui en crée un quand la compaction arrive. ⚠️ **Aucune des méthodes n'est
`inline`-par-accident** : elles sont définies dans la classe, donc implicitement `inline`, et
aucun constructeur global n'apparaît.

- [ ] **Étape 24 : le relancer et constater le succès**

`cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_input_stream`

**Discrimination :** remplacer `pos_ -= (n < pos_ ? n : pos_);` par `pos_ -= n;` fait tomber
`web_html_input_stream_unconsume_walks_back_and_never_past_zero` — et sous ASan, la lecture
qui suit devient un débordement de tampon **franc**, ce qui est le bon rouge.

- [ ] **Étape 25 : commiter**

```bash
git add src/web/html/input_stream.hpp tests/test_web_html.cpp && \
git commit -m "feat(html): le tampon plat du tokeniseur, sans point d'insertion"
```

---

### 2.6 — Le tokeniseur réduit : quatorze états, un point de code par jeton

- [ ] **Étape 26 : écrire le test qui échoue**

Ajouter à `tests/test_web_html.cpp`, en tête des inclusions :
`#include "web/html/tokenizer.hpp"`, `#include "web/engine/interrupt.hpp"`, `<variant>`,
`<vector>`, et `using namespace sshos::web;` pour `Interrupt`.

```cpp
namespace {

// UNE FORME LISIBLE D'UN JETON, et c'est l'oracle de tout ce fichier : elle
// écrit le flux tel qu'un humain le lit, donc une différence de découpage se
// voit sur une chaîne, pas sur une structure.
std::string show_token(const Token& t) {
  if (const auto* s = std::get_if<StartTagToken>(&t)) {
    std::string out = "<" + s->name;
    for (const Attribute& a : s->attrs) out += " " + a.name + "=" + a.value;
    return out + (s->self_closing ? "/>" : ">");
  }
  if (const auto* e = std::get_if<EndTagToken>(&t)) return "</" + e->name + ">";
  if (const auto* c = std::get_if<CharacterToken>(&t)) {
    return "'" + sshos::encode_utf8(c->ch) + "'";
  }
  return "EOF";
}

// TIRE TOUT LE FLUX D'UN DOCUMENT DÉJÀ CLOS, EN UN SEUL BLOC. Rend les jetons
// mis en forme ET leurs étendues, séparément : l'oracle de partition (O3, à
// écrire pour de bon à la tâche 4) a besoin des secondes.
struct Flux {
  std::vector<std::string> jetons;
  std::vector<std::pair<size_t, size_t>> etendues;
};

Flux tokenize_all(const std::string& doc) {
  InputStream s;
  s.append(doc);
  s.close();
  Tokenizer tok(s);
  Interrupt in;
  Flux f;
  for (;;) {
    Token t;
    const Yield y = tok.next(t, in);
    if (y == Yield::Done) break;
    if (y == Yield::NeedInput) {
      f.jetons.push_back("!NEEDINPUT");   // impossible sur un flux clos
      break;
    }
    if (y == Yield::Interrupted) {
      f.jetons.push_back("!INTERRUPTED");
      break;
    }
    f.jetons.push_back(show_token(t));
    const auto bornes = std::visit([](const auto& x) { return std::make_pair(x.offset, x.end); }, t);
    f.etendues.push_back(bornes);
    if (std::holds_alternative<EofToken>(t)) break;
  }
  return f;
}

std::string joined(const std::vector<std::string>& v) {
  std::string out;
  for (const std::string& s : v) out += s + "|";
  return out;
}

}  // namespace

TEST(web_html_tokenizer_reads_tags_attributes_and_text) {
  const Flux f = tokenize_all("<p class=\"a b\" id=x data-v>Bon</p>");
  CHECK_EQ(joined(f.jetons),
           std::string("<p class=a b id=x data-v=>|'B'|'o'|'n'|</p>|EOF|"));
}

TEST(web_html_tokenizer_lowercases_names_and_keeps_the_first_duplicate) {
  // LA RÈGLE DU DOUBLON WHATWG : le PREMIER gagne. Elle est ici, dans le
  // tokeniseur, et pas dans le constructeur d'arbre -- c'est la norme, et
  // c'est aussi ce qui rend l'ordre des attributs observable et stable pour
  // element.attributes au J3.
  const Flux f = tokenize_all("<DIV Id=Un id=deux CLASS=g>x</DIV>");
  CHECK_EQ(joined(f.jetons), std::string("<div id=Un class=g>|'x'|</div>|EOF|"));
}

TEST(web_html_tokenizer_handles_the_four_shapes_of_attribute_value) {
  const Flux f = tokenize_all("<a href='/x' t=\"y\" u=z v />");
  CHECK_EQ(joined(f.jetons), std::string("<a href=/x t=y u=z v=/>|EOF|"));
}

TEST(web_html_tokenizer_emits_one_token_per_code_point_not_per_byte) {
  // UN POINT DE CODE PAR JETON, comme le dit le WHATWG, JAMAIS une plage. Une
  // plage rendrait le flux SENSIBLE AU DÉCOUPAGE des append() et tuerait
  // l'oracle d'ordonnancement, qui est le plus précieux des cinq. Et « é »
  // fait DEUX octets : un tokeniseur qui compte les octets émettrait deux
  // jetons de remplacement.
  const Flux f = tokenize_all("é€");
  CHECK_EQ(joined(f.jetons), std::string("'é'|'€'|EOF|"));
  CHECK_EQ(f.etendues.size(), size_t(3));
  // ⚠️ CHAMP PAR CHAMP, ET PAS `CHECK_EQ(f.etendues[0], std::make_pair(...))` :
  // `show()` fait `os << v` et std::pair n'a pas d'operator<< -- même défaut
  // que sur un `enum class`, et même règle (« Décisions transverses », point 1).
  // Sur des size_t, CHECK_EQ imprime les deux valeurs, ce qui est tout l'intérêt.
  CHECK_EQ(f.etendues[0].first, size_t(0));
  CHECK_EQ(f.etendues[0].second, size_t(2));
  CHECK_EQ(f.etendues[1].first, size_t(2));
  CHECK_EQ(f.etendues[1].second, size_t(5));
}

TEST(web_html_tokenizer_partitions_the_source_exactly) {
  // L'ORACLE DE PARTITION (O3), DANS SA FORME LA PLUS PAUVRE -- la tâche 4
  // l'écrit pour de bon, avec la compaction et l'insertion. Ici il tient déjà,
  // et c'est LUI qui rend les décalages dignes de confiance pour
  // text_in_range() : la concaténation des étendues est exactement [0, taille).
  const std::string doc = "<p id=x>Salut é</p><b>2</b>";
  const Flux f = tokenize_all(doc);
  REQUIRE(!f.etendues.empty());
  CHECK_EQ(f.etendues.front().first, size_t(0));
  for (size_t i = 0; i + 1 < f.etendues.size(); ++i) {
    CHECK_EQ(f.etendues[i].second, f.etendues[i + 1].first);
  }
  CHECK_EQ(f.etendues.back().second, doc.size());
}

TEST(web_html_tokenizer_swallows_a_doctype_and_never_paints_it) {
  // ⚠️ PAS DE CommentToken NI DE DoctypeToken À CETTE TÂCHE (tâches 5 et 6,
  // avec leurs sept transitions de récupération et les champs public/system).
  // `<!…>` est AVALÉ : un fichier .html ordinaire commence par un DOCTYPE, et
  // sans cet état il sortirait à l'écran comme du texte. L'avaler n'est PAS un
  // bouchon -- c'est l'état BogusComment de la norme, privé de son jeton.
  const Flux f = tokenize_all("<!DOCTYPE html>\n<p>a</p>");
  CHECK_EQ(joined(f.jetons), std::string("'\n'|<p>|'a'|</p>|EOF|"));
}

TEST(web_html_tokenizer_treats_a_lone_less_than_as_text) {
  const Flux f = tokenize_all("a < b");
  CHECK_EQ(joined(f.jetons), std::string("'a'|' '|'<'|' '|'b'|EOF|"));
}
```

- [ ] **Étape 27 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_tokenizer`
Attendu : ÉCHEC de compilation — « fatal error: web/html/tokenizer.hpp: No such file or directory ».

- [ ] **Étape 28 : l'implémentation minimale, l'en-tête**

`src/web/html/tokenizer.hpp` :

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "web/engine/interrupt.hpp"
#include "web/html/input_stream.hpp"

namespace sshos::web::html {

struct Attribute {
  std::string name, value;  // nom minuscule, dédupliqué (le PREMIER gagne)
};

// TOUT JETON PORTE SON ÉTENDUE SOURCE [offset, end), EN OCTETS DU FLUX DÉCODÉ.
// Ce n'est pas de la décoration : c'est l'oracle de partition (O3), et c'est ce
// que la liste d'affichage recopie dans Segment::col_source.
struct StartTagToken {
  std::string name;
  std::vector<Attribute> attrs;
  bool self_closing = false;
  size_t offset = 0, end = 0;
};
struct EndTagToken {
  std::string name;
  size_t offset = 0, end = 0;
};

// UN POINT DE CODE PAR JETON, comme le dit le WHATWG, JAMAIS une plage. Une
// plage rendrait le flux SENSIBLE AU DÉCOUPAGE des append() et tuerait
// l'oracle d'ordonnancement (O1), le plus précieux des cinq. La fusion en
// nœuds Text appartient au constructeur d'arbre (Mutation::append_data).
struct CharacterToken {
  char32_t ch = 0;
  size_t offset = 0, end = 0;
};
struct EofToken {
  size_t offset = 0, end = 0;
};

// ⚠️ LES JETONS POSSÈDENT LEURS CHAÎNES (std::string), JAMAIS un string_view
// dans buf_ : append() réalloue, et compact() déplacera (tâche 4). C'est le
// prix explicite de la réentrance, payé une fois ici plutôt que débogué au J3
// sous ASan.
//
// ⚠️ QUATRE ALTERNATIVES ICI, SIX À LA TÂCHE 6 : DoctypeToken et CommentToken
// arrivent avec leurs sept transitions de récupération. Les ajouter fera
// échouer la compilation de CHAQUE std::visit exhaustif -- c'est le garde du
// compilateur sur un variant, et c'est le mécanisme, pas un effet de bord.
using Token = std::variant<StartTagToken, EndTagToken, CharacterToken, EofToken>;

// LES ÉTATS DE LA SECTION *Tokenization* DE LA NORME, NOMMÉS UN PAR UN, dans un
// MEMBRE `uint8_t` -- JAMAIS une position dans une fonction récursive. C'est
// cette phrase-là qui EST la suspendabilité : tout ce que le tokeniseur sait
// vit dans les membres de cette classe, rien ne vit dans la pile d'appel.
//
// ⚠️ QUATORZE ICI, SOIXANTE-DIX-SEPT À LA TÂCHE 5 (quatre-vingts dans la
// norme, moins les trois états CdataSection*, coupés -- décision 6). Ce
// tokeniseur-CI ne connaît ni référence de caractère, ni commentaire, ni
// DOCTYPE, ni RAWTEXT/RCDATA/ScriptData : `&amp;` sort tel quel, `<!…>` est
// avalé. CETTE PHRASE DOIT DISPARAÎTRE À LA TÂCHE 5, remplacée par celle du
// §7.2 -- sans elle, le fichier laisserait croire à une conformité totale.
enum class TokState : uint8_t {
  Data, TagOpen, EndTagOpen, TagName,
  BeforeAttributeName, AttributeName, AfterAttributeName, BeforeAttributeValue,
  AttributeValueDoubleQuoted, AttributeValueSingleQuoted, AttributeValueUnquoted,
  AfterAttributeValueQuoted, SelfClosingStartTag, BogusComment,
};

// POURQUOI next() A RENDU LA MAIN. enum class + -Wswitch -Werror : ajouter une
// raison sans la traiter chez l'appelant ne compile pas.
//
// QUATRE VALEURS, ET PAS CINQ : un `Suspended` a été écrit puis RETIRÉ. Dans
// une machine à TIRER, c'est l'APPELANT qui cesse de tirer ; une valeur « je
// me suis suspendu » n'aurait aucun producteur, ni au J2 ni au J3.
enum class Yield : uint8_t {
  Token,        // `out` porte un jeton ; rappeler next() tout de suite
  NeedInput,    // flux épuisé et PAS clos ; append() puis rappeler
  Interrupted,  // Interrupt::stopped() ; L'ÉTAT RESTE REPRENABLE, TEL QUEL
  Done,         // l'EofToken a été rendu ; next() rendra Done à jamais
};

class Tokenizer {
 public:
  explicit Tokenizer(InputStream& in) : in_(in) {}

  // TIRE LE PROCHAIN JETON.
  //
  // ⚠️ `Interrupt` EST CONSULTÉE UNE FOIS PAR OCTET CONSOMMÉ, EN UN SEUL
  // ENDROIT (consume()) -- pas une fois par JETON ÉMIS. Trois familles d'états
  // pourront avaler 8 Mio sans produire un seul jeton (RAWTEXT/ScriptData,
  // Comment, BogusComment) ; un poll() par jeton ne les couvrirait pas du tout.
  // Interrupt::poll() ne consulte qu'un passage sur kPollInterval (= 256), donc
  // le grain de l'octet est GRATUIT -- c'est la transposition exacte du grain
  // du GLYPHE de wrap_line() (page.cpp, ruling T7-R3 du J1).
  [[nodiscard]] Yield next(Token& out, Interrupt& in);

  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR, et la
  // convention du dépôt est massive. Le second passage de balayage.py signale
  // une API `_for_tests` que plus aucun test n'appelle ; un `state()` nu aurait
  // échappé aux DEUX passages, comme vt::Parser::state() y échappe aujourd'hui.
  [[nodiscard]] TokState state_for_tests() const { return state_; }

 private:
  [[nodiscard]] int consume(Interrupt& in);
  [[nodiscard]] Yield finish_tag(Token& out);
  [[nodiscard]] Yield at_eof(Token& out);
  [[nodiscard]] std::string& tag_name();
  [[nodiscard]] std::vector<Attribute>* attrs();

  InputStream& in_;
  TokState state_ = TokState::Data;
  std::optional<Token> current_;  // LE JETON PARTIEL, ENTRE DEUX APPELS
  size_t token_offset_ = 0;
  bool done_ = false;
  // ⚠️ PAS DE return_state_, PAS DE temp_, PAS DE char_ref_code_, PAS DE mode_
  // NI D'appropriate_end_tag_ : ce sont les membres des références de
  // caractères et des cinq ContentMode, qui arrivent à la tâche 5. Un membre
  // sans lecteur serait ici de la mémoire en écriture seule.
};

}  // namespace sshos::web::html
```

- [ ] **Étape 29 : l'implémentation minimale, le corps**

`src/web/html/tokenizer.cpp` :

```cpp
#include "web/html/tokenizer.hpp"

#include <utility>

#include "common/utf8.hpp"

namespace sshos::web::html {
namespace {

bool is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r'; }
bool is_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
char lower(int c) { return static_cast<char>((c >= 'A' && c <= 'Z') ? c + 32 : c); }

size_t nominal_length(int lead) {
  const auto b = static_cast<unsigned>(lead);
  if (b < 0x80) return 1;
  if ((b & 0xE0) == 0xC0) return 2;
  if ((b & 0xF0) == 0xE0) return 3;
  if ((b & 0xF8) == 0xF0) return 4;
  return 1;  // continuation isolée : un octet, un U+FFFD
}

// LE PREMIER GAGNE (règle du doublon WHATWG), et les noms vides sont jetés.
void dedupe(std::vector<Attribute>& attrs) {
  std::vector<Attribute> gardes;
  for (Attribute& a : attrs) {
    if (a.name.empty()) continue;
    bool deja = false;
    for (const Attribute& g : gardes) {
      if (g.name == a.name) { deja = true; break; }
    }
    if (!deja) gardes.push_back(std::move(a));
  }
  attrs = std::move(gardes);
}

}  // namespace

int Tokenizer::consume(Interrupt& in) {
  const int c = in_.next();
  // ⚠️ LE SEUL POINT DE CONSULTATION DE TOUT LE FICHIER, ET IL EST PAR OCTET
  // CONSOMMÉ. Le déplacer dans next() (une fois par jeton) rendrait
  // ininterruptibles exactement les états qui avalent le plus d'octets sans
  // rien émettre.
  if (c >= 0) in.poll();
  return c;
}

std::string& Tokenizer::tag_name() {
  if (auto* s = std::get_if<StartTagToken>(&*current_)) return s->name;
  return std::get<EndTagToken>(*current_).name;
}

// nullptr SUR UNE BALISE FERMANTE : ses attributs sont une erreur d'analyse, et
// la norme elle-même les JETTE (§14.1). Les stocker pour ne jamais les lire
// serait de la mémoire en écriture seule.
std::vector<Attribute>* Tokenizer::attrs() {
  if (auto* s = std::get_if<StartTagToken>(&*current_)) return &s->attrs;
  return nullptr;
}

Yield Tokenizer::finish_tag(Token& out) {
  state_ = TokState::Data;
  if (auto* s = std::get_if<StartTagToken>(&*current_)) {
    s->end = in_.pos();
    dedupe(s->attrs);
  } else {
    std::get<EndTagToken>(*current_).end = in_.pos();
  }
  out = std::move(*current_);
  current_.reset();
  return Yield::Token;
}

Yield Tokenizer::at_eof(Token& out) {
  // LE JETON PARTIEL EST JETÉ, PAS ÉMIS : une balise coupée par la fin du
  // document est une erreur d'analyse, et la norme jette le jeton. Le document
  // se termine PROPREMENT, sur un arbre tronqué.
  done_ = true;
  current_.reset();
  out = EofToken{in_.pos(), in_.pos()};
  return Yield::Token;
}

Yield Tokenizer::next(Token& out, Interrupt& in) {
  if (done_) return Yield::Done;
  for (;;) {
    // L'ÉTAT RESTE REPRENABLE, TEL QUEL : rien n'a été consommé depuis le
    // dernier octet, et le jeton partiel vit dans current_.
    if (in.stopped()) return Yield::Interrupted;

    const int c = in_.peek();
    // ⚠️ closed() EST LU ICI, ET C'EST LE POINT LE PLUS FACILE À RATER DE TOUT
    // LE FICHIER : -1 ne veut pas dire « fin du document », il veut dire « pas
    // encore ». Sans cette ligne, une balise à cheval sur deux tranches serait
    // vue comme une fin de document -- et le défaut ne se verrait QUE sur
    // certains découpages.
    if (c < 0 && !in_.closed()) return Yield::NeedInput;
    const bool fin = (c < 0);

    switch (state_) {
      case TokState::Data: {
        if (fin) return at_eof(out);
        if (c == '<') {
          token_offset_ = in_.pos();
          (void)consume(in);
          state_ = TokState::TagOpen;
          break;
        }
        const size_t off = in_.pos();
        const size_t besoin = nominal_length(c);
        std::string sequence;
        for (size_t k = 0; k < besoin; ++k) {
          const int b = in_.peek(k);
          if (b < 0) break;
          sequence += static_cast<char>(b);
        }
        // MÊME LECTURE DE closed() : une séquence UTF-8 coupée par une
        // frontière de tranche n'est PAS une séquence tronquée.
        if (sequence.size() < besoin && !in_.closed()) return Yield::NeedInput;
        char32_t cp = 0;
        const size_t used = utf8_decode(sequence, 0, cp);
        for (size_t k = 0; k < used; ++k) (void)consume(in);
        out = CharacterToken{cp, off, in_.pos()};
        return Yield::Token;
      }

      case TokState::TagOpen: {
        if (fin) {
          state_ = TokState::Data;
          out = CharacterToken{U'<', token_offset_, in_.pos()};
          return Yield::Token;
        }
        if (c == '/') {
          (void)consume(in);
          state_ = TokState::EndTagOpen;
          break;
        }
        if (is_alpha(c)) {  // RECONSOMMÉ dans TagName, comme la norme
          StartTagToken s;
          s.offset = token_offset_;
          current_ = Token(std::move(s));
          state_ = TokState::TagName;
          break;
        }
        if (c == '!') {
          (void)consume(in);
          state_ = TokState::BogusComment;
          break;
        }
        state_ = TokState::Data;
        out = CharacterToken{U'<', token_offset_, in_.pos()};
        return Yield::Token;
      }

      case TokState::EndTagOpen: {
        if (fin) {
          state_ = TokState::Data;
          out = CharacterToken{U'<', token_offset_, in_.pos()};
          return Yield::Token;
        }
        if (is_alpha(c)) {
          EndTagToken e;
          e.offset = token_offset_;
          current_ = Token(std::move(e));
          state_ = TokState::TagName;
          break;
        }
        if (c == '>') {  // `</>` : rien n'est émis, la norme fait de même
          (void)consume(in);
          state_ = TokState::Data;
          break;
        }
        state_ = TokState::BogusComment;
        break;
      }

      case TokState::TagName: {
        if (fin) return at_eof(out);
        (void)consume(in);
        if (is_space(c)) { state_ = TokState::BeforeAttributeName; break; }
        if (c == '/') { state_ = TokState::SelfClosingStartTag; break; }
        if (c == '>') return finish_tag(out);
        tag_name() += lower(c);
        break;
      }

      case TokState::BeforeAttributeName: {
        if (fin) return at_eof(out);
        if (is_space(c)) { (void)consume(in); break; }
        if (c == '/') { (void)consume(in); state_ = TokState::SelfClosingStartTag; break; }
        if (c == '>') { (void)consume(in); return finish_tag(out); }
        if (auto* a = attrs()) a->push_back(Attribute{});
        state_ = TokState::AttributeName;
        break;
      }

      case TokState::AttributeName: {
        if (fin) return at_eof(out);
        if (is_space(c) || c == '/' || c == '>') {  // RECONSOMMÉ
          state_ = TokState::AfterAttributeName;
          break;
        }
        (void)consume(in);
        if (c == '=') { state_ = TokState::BeforeAttributeValue; break; }
        if (auto* a = attrs(); a != nullptr && !a->empty()) a->back().name += lower(c);
        break;
      }

      case TokState::AfterAttributeName: {
        if (fin) return at_eof(out);
        if (is_space(c)) { (void)consume(in); break; }
        if (c == '=') { (void)consume(in); state_ = TokState::BeforeAttributeValue; break; }
        if (c == '/') { (void)consume(in); state_ = TokState::SelfClosingStartTag; break; }
        if (c == '>') { (void)consume(in); return finish_tag(out); }
        if (auto* a = attrs()) a->push_back(Attribute{});
        state_ = TokState::AttributeName;
        break;
      }

      case TokState::BeforeAttributeValue: {
        if (fin) return at_eof(out);
        if (is_space(c)) { (void)consume(in); break; }
        if (c == '"') { (void)consume(in); state_ = TokState::AttributeValueDoubleQuoted; break; }
        if (c == '\'') { (void)consume(in); state_ = TokState::AttributeValueSingleQuoted; break; }
        if (c == '>') { (void)consume(in); return finish_tag(out); }
        state_ = TokState::AttributeValueUnquoted;
        break;
      }

      case TokState::AttributeValueDoubleQuoted:
      case TokState::AttributeValueSingleQuoted: {
        if (fin) return at_eof(out);
        const int guillemet = (state_ == TokState::AttributeValueDoubleQuoted) ? '"' : '\'';
        (void)consume(in);
        if (c == guillemet) { state_ = TokState::AfterAttributeValueQuoted; break; }
        if (auto* a = attrs(); a != nullptr && !a->empty()) {
          a->back().value += static_cast<char>(c);
        }
        break;
      }

      case TokState::AttributeValueUnquoted: {
        if (fin) return at_eof(out);
        if (is_space(c)) { (void)consume(in); state_ = TokState::BeforeAttributeName; break; }
        if (c == '>') { (void)consume(in); return finish_tag(out); }
        (void)consume(in);
        if (auto* a = attrs(); a != nullptr && !a->empty()) {
          a->back().value += static_cast<char>(c);
        }
        break;
      }

      case TokState::AfterAttributeValueQuoted: {
        if (fin) return at_eof(out);
        if (is_space(c)) { (void)consume(in); state_ = TokState::BeforeAttributeName; break; }
        if (c == '/') { (void)consume(in); state_ = TokState::SelfClosingStartTag; break; }
        if (c == '>') { (void)consume(in); return finish_tag(out); }
        state_ = TokState::BeforeAttributeName;  // RECONSOMMÉ
        break;
      }

      case TokState::SelfClosingStartTag: {
        if (fin) return at_eof(out);
        if (c == '>') {
          (void)consume(in);
          if (auto* s = std::get_if<StartTagToken>(&*current_)) s->self_closing = true;
          return finish_tag(out);
        }
        state_ = TokState::BeforeAttributeName;  // RECONSOMMÉ
        break;
      }

      case TokState::BogusComment: {
        // AVALÉ SANS JETON JUSQU'À LA TÂCHE 6 : `<!DOCTYPE html>` et `<!--x-->`
        // disparaissent au lieu de sortir en texte à l'écran. La tâche 6 pose
        // CommentToken et DoctypeToken ICI, et ce commentaire disparaît avec.
        if (fin) return at_eof(out);
        (void)consume(in);
        if (c == '>') state_ = TokState::Data;
        break;
      }
    }
  }
}

}  // namespace sshos::web::html
```

- [ ] **Étape 30 : le relancer et constater le succès**

`cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_tokenizer`

⚠️ **Le `switch` n'a pas de `default:`**, et il ne doit jamais en avoir : c'est `-Wswitch
-Werror` qui rendra impossible d'ajouter l'un des soixante-trois états de la tâche 5 sans
écrire sa transition.

- [ ] **Étape 31 : commiter**

```bash
git add src/web/html/tokenizer.hpp src/web/html/tokenizer.cpp tests/test_web_html.cpp && \
git commit -m "feat(html): quatorze etats, un point de code par jeton"
```

---

### 2.7 — La suspension : le même flux quel que soit le calendrier

- [ ] **Étape 32 : écrire le test qui échoue**

Ajouter à `tests/test_web_html.cpp` (inclure `common/utf8.hpp` pour `encode_utf8`, déjà
nécessaire à `show_token`).

```cpp
namespace {

// TIRE LE FLUX EN ALIMENTANT PAR TRANCHES DE `taille`, exactement comme
// HtmlPage le fera avec kFeedSlice. C'est la forme la plus pauvre de l'oracle
// d'ordonnancement (O1) -- la tâche 4 l'écrit pour de bon, avec ses trois axes
// croisés. Elle est ici parce qu'un tokeniseur suspendable INVENTE le défaut
// qu'elle attrape : de l'état laissé dans une variable locale à travers un
// `return`.
std::vector<std::string> tokenize_by_slices(const std::string& doc, size_t taille) {
  InputStream s;
  Tokenizer tok(s);
  Interrupt in;
  std::vector<std::string> out;
  size_t fed = 0;
  for (;;) {
    Token t;
    const Yield y = tok.next(t, in);
    if (y == Yield::Done) break;
    if (y == Yield::Interrupted) { out.push_back("!INTERRUPTED"); break; }
    if (y == Yield::NeedInput) {
      if (fed >= doc.size()) {
        s.close();
      } else {
        const size_t n = std::min(taille, doc.size() - fed);
        s.append(std::string_view(doc).substr(fed, n));
        fed += n;
      }
      continue;
    }
    out.push_back(show_token(t));
    if (std::holds_alternative<EofToken>(t)) break;
  }
  return out;
}

}  // namespace

TEST(web_html_tokenizer_yields_the_same_tokens_whatever_the_slicing) {
  // LE DOCUMENT EST CHOISI POUR QUE CHAQUE FRONTIÈRE MORDE : un nom de balise,
  // un nom d'attribut, une valeur entre guillemets, une séquence UTF-8 de deux
  // octets et une balise fermante tombent tour à tour à cheval selon la
  // tranche.
  const std::string doc =
      "<article data-id=\"42\" class='long nom'>Café très chaud</article><br/>";
  const std::vector<std::string> reference = tokenize_by_slices(doc, doc.size());
  CHECK(!reference.empty());
  for (size_t taille = 1; taille <= doc.size(); ++taille) {
    const std::vector<std::string> autre = tokenize_by_slices(doc, taille);
    CHECK_EQ(joined(autre), joined(reference));
  }
}

TEST(web_html_tokenizer_needs_input_instead_of_inventing_the_end_of_a_tag) {
  // ⚠️ LE DÉFAUT QUE CE CAS TUE : un tokeniseur qui lit `peek() == -1` comme
  // « fin du document » ferme la balise sur `<div cla` et produit un élément
  // `<cla>`. Il ne se voit QUE si la tranche coupe à l'intérieur d'une balise
  // -- donc jamais si le corps arrive d'un seul bloc, donc jamais au J1.
  InputStream s;
  Tokenizer tok(s);
  Interrupt in;
  s.append("<div cla");
  Token t;
  CHECK(tok.next(t, in) == Yield::NeedInput);
  CHECK(tok.state_for_tests() == TokState::AttributeName);
  s.append("ss=x>fin");
  CHECK(tok.next(t, in) == Yield::Token);
  CHECK_EQ(show_token(t), std::string("<div class=x>"));
  CHECK(tok.next(t, in) == Yield::Token);
  CHECK_EQ(show_token(t), std::string("'f'"));
}

TEST(web_html_tokenizer_stops_and_resumes_exactly_where_it_stopped) {
  // ⚠️ POURQUOI 300 CARACTÈRES : Interrupt::poll() ne consulte sa source qu'UN
  // PASSAGE SUR 256 (kPollInterval). Sur un document court, la source ne serait
  // JAMAIS consultée et le cas passerait au vert sans rien exercer -- le test
  // complaisant type. La source ne rend vrai QU'UNE FOIS : sans cela, la
  // reprise serait interrompue à son tour et le cas ne prouverait rien.
  std::string doc;
  for (int i = 0; i < 100; ++i) doc += "<b>x</b>";
  int vues = 0;
  Interrupt in([&] { return ++vues == 1; });

  InputStream s;
  s.append(doc);
  s.close();
  Tokenizer tok(s);

  std::vector<std::string> jetons;
  Token t;
  for (;;) {
    const Yield y = tok.next(t, in);
    if (y == Yield::Done) break;
    if (y == Yield::Interrupted) break;
    jetons.push_back(show_token(t));
    if (std::holds_alternative<EofToken>(t)) break;
  }
  CHECK(in.stopped());
  CHECK(!jetons.empty());
  const size_t avant = jetons.size();
  CHECK(avant < 301);   // il s'est arrêté AVANT la fin : sinon rien n'est prouvé

  // LA REPRISE : le moteur fait exactement cela (interrupt_->reset() avant
  // chaque passe de mise en page, renderer.cpp:435).
  in.reset();
  for (;;) {
    const Yield y = tok.next(t, in);
    if (y == Yield::Done) break;
    if (y == Yield::Interrupted) { jetons.push_back("!INTERRUPTED"); break; }
    jetons.push_back(show_token(t));
    if (std::holds_alternative<EofToken>(t)) break;
  }
  CHECK(jetons.size() > avant);

  // ET LE FLUX COMPLET EST IDENTIQUE À CELUI D'UNE PASSE SANS INTERRUPTION :
  // la reprise n'a ni perdu, ni dupliqué, ni décalé un seul jeton.
  const Flux droit = tokenize_all(doc);
  CHECK_EQ(joined(jetons), joined(droit.jetons));
}
```

- [ ] **Étape 33 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_tokenizer`
Attendu : les trois cas passent **si** 2.6 a été écrite correctement. **C'est le point du
cycle** : ils ne testent pas du code neuf, ils testent la propriété qui distingue un tokeniseur
reprenable d'un tokeniseur qui n'a jamais été coupé. S'ils tombent, c'est un vrai défaut de 2.6.

- [ ] **Étape 34 : l'implémentation minimale**

Aucune ligne neuve attendue. **Discrimination, à faire réellement** :

| Ligne retirée dans `tokenizer.cpp` | Cas qui doit tomber |
|---|---|
| `if (c < 0 && !in_.closed()) return Yield::NeedInput;` | `web_html_tokenizer_needs_input_instead_of_inventing_the_end_of_a_tag` **et** `..._yields_the_same_tokens_whatever_the_slicing` |
| `if (sequence.size() < besoin && !in_.closed()) return Yield::NeedInput;` | `..._yields_the_same_tokens_whatever_the_slicing` (sur « Café ») |
| `if (in.stopped()) return Yield::Interrupted;` | `..._stops_and_resumes_exactly_where_it_stopped` |
| `if (c >= 0) in.poll();` dans `consume()` | idem — la source n'est jamais consultée, `in.stopped()` reste faux |

⚠️ **Chacune de ces quatre lignes est exécutée dix fois contre le code d'avant** : une
exécution unique ne distingue pas « discriminant » de « discriminant une fois sur deux ».

- [ ] **Étape 35 : commiter**

```bash
git add tests/test_web_html.cpp && \
git commit -m "test(html): le meme flux quel que soit le decoupage, et la reprise"
```

---

### 2.8 — `TreeBuilder` : de quoi obtenir un `<body>` et des `<p>`

- [ ] **Étape 36 : écrire le test qui échoue**

Ajouter à `tests/test_web_html.cpp` (`#include "web/html/tree_builder.hpp"`,
`#include "web/dom/document.hpp"`, `#include "web/dom/mutation.hpp"`).

```cpp
namespace {

// La MÊME sérialisation canonique que tests/test_web_dom.cpp -- recopiée
// plutôt que partagée : un en-tête de test commun ferait qu'un défaut dans
// l'oracle ferait tomber deux fichiers de la même façon, et masquerait lequel
// des deux modules a bougé.
//
// ⚠️ CE NOM EST PRIS, ET LA TÂCHE 6 NE DOIT PAS LE REPRENDRE. Elle ajoute dans
// CE MÊME FICHIER une seconde sérialisation, au format tree-construction de
// html5lib (« | <html> », deux espaces par niveau, attributs triés) : elle
// s'appellera `serialize_h5(doc)`. Deux fonctions homonymes d'arités
// différentes formeraient une SURCHARGE, qui compile et qui rend illisible
// laquelle des deux un cas appelle.
std::string serialize_tree(const sshos::web::dom::Document& d, sshos::web::dom::NodeId n) {
  using namespace sshos::web::dom;
  if (!d.alive(n)) return "<mort>";
  std::string out;
  switch (*d.kind(n)) {
    case NodeKind::Document: out += "#document"; break;
    case NodeKind::DocumentType: out += "<!DOCTYPE " + std::string(*d.local_name(n)) + ">"; break;
    case NodeKind::Element: out += "<" + std::string(*d.local_name(n)) + ">"; break;
    case NodeKind::Text: out += "\"" + std::string(*d.data(n)) + "\""; break;
    case NodeKind::Comment: out += "<!--" + std::string(*d.data(n)) + "-->"; break;
  }
  out += "(";
  for (std::optional<NodeId> c = d.first_child(n); c; c = d.next_sibling(*c)) {
    out += serialize_tree(d, *c);
  }
  return out + ")";
}

// Fait passer un document entier par tokeniseur + constructeur d'arbre.
//
// ⚠️ CE PILOTE EST NU : il n'honore aucune `Action` autre que `Stop`, parce que
// `Action` n'en a que deux à cette tâche. LA TÂCHE 6 DOIT REVENIR ICI et lui
// faire traiter `Action::SwitchTokenizer` (`tok.set_content_mode(tb.requested_mode(),
// tb.requested_end_tag())`), sans quoi `<title>a<b>c</title>` se tokeniserait ici
// autrement que dans `HtmlParser` -- deux autorités sur le même état, et les six
// cas de cette section mentiraient sur ce que le moteur fait vraiment.
void build_tree(const std::string& doc, sshos::web::dom::Document& d,
                sshos::web::dom::Mutation& m) {
  InputStream s;
  s.append(doc);
  s.close();
  Tokenizer tok(s);
  TreeBuilder tb(m, d.root());
  Interrupt in;
  bool arrete = false;
  for (;;) {
    Token t;
    const Yield y = tok.next(t, in);
    if (y != Yield::Token) break;
    if (!arrete && tb.accept(t) == TreeBuilder::Action::Stop) arrete = true;
    if (std::holds_alternative<EofToken>(t)) break;
  }
}

}  // namespace

TEST(web_html_tree_builder_synthesizes_html_head_and_body) {
  // RÈGLE 1 DE LA RÉCUPÉRATION (§7.4) : <html>, <head>, <body> sont
  // SYNTHÉTISÉS s'ils manquent, dans cet ordre, dès le premier jeton qui
  // l'exige. C'est ce qui donne à Document::body() une valeur TOUJOURS définie,
  // et donc au mode lecture un point de départ. Sans elle, une page sans
  // <body> peint un ÉCRAN BLANC.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<p>a</p>", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"a\"))))"));
  CHECK(d.body().valid());
  CHECK(d.head().valid());
}

TEST(web_html_tree_builder_does_not_duplicate_an_explicit_html_head_body) {
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<html><head><title>Titre</title></head><body><p>a</p><p>b</p></body></html>",
             d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>(<title>(\"Titre\"))"
                       "<body>(<p>(\"a\")<p>(\"b\"))))"));
  // ET LE PREMIER LECTEUR RÉEL DE Document::title() : le <title> passe par
  // RCDATA à la tâche 5, mais il est DÉJÀ dans l'arbre, au bon endroit.
  CHECK_EQ(std::string(d.title()), std::string("Titre"));
}

TEST(web_html_tree_builder_glues_characters_into_one_text_node) {
  // LE CAS CHAUD : les caractères arrivent UN PAR JETON. Un nœud Text par
  // point de code produirait quatre-vingt-dix mille nœuds pour un paragraphe
  // ordinaire, et l'étendue source de chacun serait juste -- ce qui rendrait
  // le défaut invisible à toute assertion de texte.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<p>abc</p>", d, m);
  const sshos::web::dom::NodeId p = *d.first_child(d.body());
  const sshos::web::dom::NodeId t = *d.first_child(p);
  CHECK_EQ(std::string(*d.data(t)), std::string("abc"));
  CHECK(!d.next_sibling(t).has_value());
  // L'ÉTENDUE COUVRE LES TROIS : c'est elle que le mode lecture recopiera dans
  // col_source, et text_in_range() rendrait « a » au lieu de « abc » sans elle.
  CHECK(*d.span(t) == (sshos::web::dom::SourceSpan{3, 6}));
}

TEST(web_html_tree_builder_drops_an_end_tag_with_no_open_element) {
  // RÈGLE 4, MOITIÉ HAUTE : balise fermante sans ouvrante correspondante,
  // JETÉE SANS BRUIT. Les cinq autres règles de récupération sont la TÂCHE 6 :
  // ce cas épingle celle-ci pour qu'un document mal formé ne PLANTE pas dès
  // maintenant, pas pour prétendre que la récupération est écrite.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("</div><p>a</span></p>", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"a\"))))"));
}

TEST(web_html_tree_builder_unwinds_everything_at_end_of_file) {
  // RÈGLE 6 : à EOF tout est dépilé, AUCUN nœud n'est jeté. Un <p> jamais
  // refermé est un cas ORDINAIRE, pas une erreur.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<p>a<b>gras", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"a\"<b>(\"gras\")))))"));
}

TEST(web_html_tree_builder_stops_after_the_closing_html_tag) {
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<p>a</p></html><p>b</p>", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"a\"))))"));
}
```

- [ ] **Étape 37 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_tree_builder`
Attendu : ÉCHEC de compilation — « fatal error: web/html/tree_builder.hpp: No such file or directory ».

- [ ] **Étape 38 : l'implémentation minimale**

`src/web/html/tree_builder.hpp` :

```cpp
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "web/dom/mutation.hpp"
#include "web/dom/node.hpp"
#include "web/html/tokenizer.hpp"

namespace sshos::web::html {

// ⚠️ IL REÇOIT UNE `Mutation`, PAS UN `Document`. C'est ce qui rend « web/dom
// ne connaît pas web/html » STRUCTUREL : le constructeur d'arbre n'a
// littéralement pas d'autre verbe à sa disposition que ceux que JavaScript
// aura au J3.
//
// ⚠️ CE CONSTRUCTEUR D'ARBRE EST ÉCRIT POUR ÊTRE REMPLACÉ, PAS ÉTENDU. Il n'a
// NI les 23 modes d'insertion, NI l'algorithme d'adoption, NI la liste
// d'éléments de mise en forme actifs, NI le foster parenting (décision 1) :
// ceux-là arrivent au J5a, avec de vraies pages. Il ne parle au DOM que par
// Mutation et au tokeniseur que par les jetons. SI CETTE RÉÉCRITURE TOUCHE
// Document, Mutation, InputStream OU HostObject, C'EST QUE LA COUTURE ÉTAIT
// MAUVAISE.
//
// ⚠️ ET DE SES SIX RÈGLES DE RÉCUPÉRATION, CETTE TÂCHE N'EN ÉCRIT QUE TROIS :
// la 1 (synthèse de html/head/body), la 4 haute (balise fermante orpheline
// jetée) et la 6 (dépilement à EOF). Les éléments VIDES (règle 2), les
// AUTO-FERMETURES `<li>`/`<p>`/`<h1>` (règle 3), le dépilement jusqu'à un
// élément plus bas dans la pile (règle 4 basse) et le traitement documenté de
// l'élément inconnu (règle 5) sont la TÂCHE 6. Conséquence à connaître :
// **aucun élément vide dans les fixtures de cette tâche** -- un `<br>` ouvrirait
// et ne se refermerait jamais.
class TreeBuilder {
 public:
  TreeBuilder(dom::Mutation& mut, dom::NodeId document_root) : mut_(mut), root_(document_root) {}

  // ⚠️ DEUX VALEURS ICI, QUATRE AU JALON COMPLET. `SwitchTokenizer` arrive à la
  // tâche 6 (RAWTEXT sur <style>/<xmp>, RCDATA sur <title>/<textarea>) et
  // `RunScript` à la tâche 9. Les poser aujourd'hui donnerait deux branches
  // mortes chez leur unique consommateur (HtmlParser::pump) que rien ne
  // produirait -- et `-Wswitch -Werror` rendra leur ajout impossible à oublier
  // le jour venu. C'est le mécanisme, pas un raccourci.
  enum class Action : uint8_t {
    Continue,  // rien de particulier
    Stop,      // </html> traité : plus rien n'entre dans l'arbre
  };

  [[nodiscard]] Action accept(const Token& t);

 private:
  void ensure_skeleton();
  [[nodiscard]] dom::NodeId current() const;

  dom::Mutation& mut_;
  dom::NodeId root_;
  dom::NodeId html_ = dom::kNullNode;
  dom::NodeId head_ = dom::kNullNode;
  dom::NodeId body_ = dom::kNullNode;
  std::vector<dom::NodeId> open_;
  // ⚠️ LE NOM DE CHAQUE ÉLÉMENT DE `open_`, MÊME INDICE, ET C'EST DÉLIBÉRÉ :
  // le constructeur d'arbre ne tient qu'une PORTE D'ÉCRITURE, jamais un
  // Document, donc il ne peut pas relire local_name(). Il tient donc SA PROPRE
  // pile -- exactement ce que dit le §8.4, et c'est ce qui permet de ne livrer
  // ni Document::attrs(), ni previous_sibling(), ni last_child().
  std::vector<std::string> noms_;
  dom::NodeId text_ = dom::kNullNode;  // le nœud Text ouvert, pour append_data
  bool stopped_ = false;
};

}  // namespace sshos::web::html
```

`src/web/html/tree_builder.cpp` :

```cpp
#include "web/html/tree_builder.hpp"

#include <string>

#include "common/utf8.hpp"

namespace sshos::web::html {

void TreeBuilder::ensure_skeleton() {
  if (body_.valid()) return;
  // RÈGLE 1, DANS CET ORDRE. Aucun retour n'est examiné : au plafond de nœuds
  // create_* rend kNullNode, insert_before refuse, et tout devient une suite
  // de non-opérations -- l'analyse se termine PROPREMENT sur un document vide
  // au lieu de planter. C'est le contrat de la porte, pas une négligence.
  html_ = mut_.create_element("html", dom::SourceSpan{});
  (void)mut_.insert_before(root_, html_, dom::kNullNode);
  head_ = mut_.create_element("head", dom::SourceSpan{});
  (void)mut_.insert_before(html_, head_, dom::kNullNode);
  body_ = mut_.create_element("body", dom::SourceSpan{});
  (void)mut_.insert_before(html_, body_, dom::kNullNode);
  open_.assign({html_, body_});
  noms_.assign({std::string("html"), std::string("body")});
}

dom::NodeId TreeBuilder::current() const {
  return open_.empty() ? root_ : open_.back();
}

TreeBuilder::Action TreeBuilder::accept(const Token& t) {
  if (stopped_) return Action::Stop;

  if (const auto* s = std::get_if<StartTagToken>(&t)) {
    ensure_skeleton();
    text_ = dom::kNullNode;
    // LES TROIS ÉLÉMENTS DE STRUCTURE NE SE DÉDOUBLENT PAS : la balise
    // explicite désigne l'élément DÉJÀ synthétisé, et ses attributs s'y
    // posent. Sans cette branche, `<html><body>` produirait deux <html>
    // imbriqués et Document::body() désignerait le mauvais.
    if (s->name == "html" || s->name == "head" || s->name == "body") {
      const dom::NodeId cible = (s->name == "html") ? html_ : (s->name == "head" ? head_ : body_);
      for (const Attribute& a : s->attrs) (void)mut_.set_attr(cible, a.name, a.value);
      open_.assign({html_});
      noms_.assign({std::string("html")});
      if (s->name != "html") {
        open_.push_back(cible);
        noms_.push_back(s->name);
      }
      return Action::Continue;
    }
    const dom::NodeId e = mut_.create_element(s->name, dom::SourceSpan{s->offset, s->end});
    for (const Attribute& a : s->attrs) (void)mut_.set_attr(e, a.name, a.value);
    (void)mut_.insert_before(current(), e, dom::kNullNode);
    // ⚠️ EMPILÉ MÊME SI L'INSERTION A ÉCHOUÉ : la pile doit rester le miroir
    // du BALISAGE, sinon la balise fermante correspondante dépilerait un
    // élément qui n'est pas le sien. Un nœud mort dans la pile est traité par
    // current() -- insert_before le refusera, et c'est tout.
    open_.push_back(e);
    noms_.push_back(s->name);
    return Action::Continue;
  }

  if (const auto* e = std::get_if<EndTagToken>(&t)) {
    text_ = dom::kNullNode;
    if (e->name == "html") {
      // ⚠️ LE J2 S'ARRÊTE À `</html>`, ET LA NORME NON : elle continue
      // d'insérer dans le corps (mode « after after body »). Ce raccourci
      // disparaît avec les 23 modes d'insertion, au J5a. Écrit ici pour que
      // personne ne croie que c'est le comportement conforme.
      stopped_ = true;
      return Action::Stop;
    }
    if (e->name == "head" || e->name == "body") {
      ensure_skeleton();
      return Action::Continue;
    }
    // RÈGLE 4, MOITIÉ HAUTE : sans ouvrante correspondante, JETÉE SANS BRUIT.
    // La boucle s'arrête AU-DESSUS des indices 0 et 1 (<html> et <body>/<head>)
    // : ni l'un ni l'autre ne se dépile par une balise fermante ordinaire,
    // sans quoi la suite du document s'insérerait sous le Document lui-même.
    for (size_t i = open_.size(); i-- > 2;) {
      if (noms_[i] == e->name) {
        open_.resize(i);
        noms_.resize(i);
        break;
      }
    }
    return Action::Continue;
  }

  if (const auto* c = std::get_if<CharacterToken>(&t)) {
    ensure_skeleton();
    const std::string octets = encode_utf8(c->ch);
    const dom::SourceSpan sp{c->offset, c->end};
    if (!text_.valid()) {
      text_ = mut_.create_text(octets, sp);
      (void)mut_.insert_before(current(), text_, dom::kNullNode);
    } else {
      (void)mut_.append_data(text_, octets, sp);
    }
    return Action::Continue;
  }

  // EofToken -- RÈGLE 6 : tout est dépilé, AUCUN nœud n'est jeté.
  open_.clear();
  noms_.clear();
  text_ = dom::kNullNode;
  return Action::Continue;
}

}  // namespace sshos::web::html
```

- [ ] **Étape 39 : le relancer et constater le succès**

`cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_tree_builder`

**Discrimination :** retirer `ensure_skeleton()` de la branche `CharacterToken` fait tomber
`..._synthesizes_html_head_and_body` (un document qui commence par du texte n'a plus de corps) ;
retirer la branche html/head/body fait tomber `..._does_not_duplicate_an_explicit_html_head_body` ;
retirer `text_ = dom::kNullNode;` des branches de balise fait tomber
`..._glues_characters_into_one_text_node` (le texte d'après une balise se colle au nœud d'avant).

- [ ] **Étape 40 : commiter**

```bash
git add src/web/html/tree_builder.hpp src/web/html/tree_builder.cpp tests/test_web_html.cpp && \
git commit -m "feat(html): un arbre avec un corps, trois regles de recuperation sur six"
```

---

### 2.9 — `HtmlParser` : le pilote, et la promesse qu'il n'est jamais réentré

- [ ] **Étape 41 : écrire le test qui échoue**

Ajouter à `tests/test_web_html.cpp` (`#include "web/html/parser.hpp"`).

```cpp
TEST(web_html_parser_builds_a_tree_from_slices_and_says_when_it_needs_more) {
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  HtmlParser parser(m, d.root());
  Interrupt in;

  const std::string doc = "<p>un</p><p>deux</p>";
  size_t fed = 0;
  int tours = 0;
  for (;;) {
    const ParseStatus st = parser.pump(in);
    if (st == ParseStatus::Done) break;
    if (st == ParseStatus::Interrupted) { CHECK(false); break; }
    // NeedInput : LA TRANCHE SUIVANTE, quatre octets à la fois -- c'est ce
    // découpage-là qui rend la reprise au milieu d'un jeton exercée en
    // PRODUCTION, sur chaque page.
    if (fed >= doc.size()) {
      parser.close();
    } else {
      const size_t n = std::min<size_t>(4, doc.size() - fed);
      parser.append(std::string_view(doc).substr(fed, n));
      fed += n;
    }
    if (++tours > 100) { CHECK(false); break; }   // jamais de boucle infinie
  }
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"un\")<p>(\"deux\"))))"));

  // APRÈS Done, pump() RESTE À Done : rien ne se rejoue, rien ne se duplique.
  CHECK(parser.pump(in) == ParseStatus::Done);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"un\")<p>(\"deux\"))))"));
}

TEST(web_html_parser_hands_back_the_control_when_interrupted_and_resumes) {
  // ⚠️ `Interrupted` EST UN ABANDON DE COURTOISIE, pas une suspension
  // sémantique : l'analyseur POURRAIT continuer, on lui demande de rendre la
  // main. Le moteur A LE DROIT DE BLOQUER (§3.3 du maître) : ce n'est JAMAIS
  // un budget de trame qui le produit, seulement Interrupt::stopped().
  std::string doc;
  for (int i = 0; i < 100; ++i) doc += "<p>x</p>";
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  HtmlParser parser(m, d.root());
  parser.append(doc);
  parser.close();

  int vues = 0;
  Interrupt in([&] { return ++vues == 1; });
  CHECK(parser.pump(in) == ParseStatus::Interrupted);
  CHECK(in.stopped());
  const std::string partiel = serialize_tree(d, d.root());
  CHECK(partiel.find("<p>") != std::string::npos);   // il a commencé
  CHECK(partiel.size() < 100 * 14);                  // et il n'a PAS fini

  in.reset();
  CHECK(parser.pump(in) == ParseStatus::Done);
  const std::string complet = serialize_tree(d, d.root());
  CHECK(complet.size() > partiel.size());

  // LE MÊME DOCUMENT, D'UNE SEULE TRAITE : la reprise n'a ni perdu, ni
  // dupliqué, ni décalé un seul nœud.
  sshos::web::dom::Document d2;
  sshos::web::dom::Mutation m2(d2);
  HtmlParser p2(m2, d2.root());
  p2.append(doc);
  p2.close();
  Interrupt libre;
  CHECK(p2.pump(libre) == ParseStatus::Done);
  CHECK_EQ(complet, serialize_tree(d2, d2.root()));
}
```

- [ ] **Étape 42 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_parser`
Attendu : ÉCHEC de compilation — « fatal error: web/html/parser.hpp: No such file or directory ».

- [ ] **Étape 43 : l'implémentation minimale**

`src/web/html/parser.hpp` :

```cpp
#pragma once

#include <cstdint>
#include <string_view>

#include "web/dom/mutation.hpp"
#include "web/dom/node.hpp"
#include "web/engine/interrupt.hpp"
#include "web/html/input_stream.hpp"
#include "web/html/tokenizer.hpp"
#include "web/html/tree_builder.hpp"

namespace sshos::web::html {

// ⚠️ TROIS VALEURS ICI, QUATRE AU JALON COMPLET, ET LES DEUX QUI MANQUENT N'ONT
// AUCUN RAPPORT ENTRE ELLES :
//   - `Interrupted` est un ABANDON DE COURTOISIE. Il POURRAIT continuer ; on
//     lui demande de rendre la main. Il est ICI parce qu'Interrupt existe.
//   - `AwaitingScript` sera une SUSPENSION SÉMANTIQUE : l'analyseur ne peut
//     PAS continuer, quel que soit le temps qu'on lui donne -- les octets
//     suivants n'existent pas encore, un script doit les produire. Il arrive à
//     la TÂCHE 9, et `-Wswitch -Werror` obligera HtmlPage::layout() à écrire sa
//     branche. Les deux vivront dans la même énumération précisément pour
//     qu'un lecteur ne puisse pas les confondre sans le voir.
enum class ParseStatus : uint8_t { Done, NeedInput, Interrupted };

class HtmlParser {
 public:
  HtmlParser(dom::Mutation& mut, dom::NodeId document_root)
      : tok_(in_), tb_(mut, document_root) {}

  void append(std::string_view utf8) { in_.append(utf8); }
  void close() { in_.close(); }

  // AVANCE AUTANT QUE POSSIBLE : tire des jetons, les donne au constructeur
  // d'arbre, jusqu'à l'une des issues.
  //
  // ⚠️ `pump()` N'EST JAMAIS RÉENTRÉE, et c'est la thèse de tout le module :
  // le tokeniseur n'appelle jamais le constructeur d'arbre, le constructeur
  // d'arbre n'appellera jamais de script. Un script s'exécutera APRÈS son
  // retour, jamais depuis l'intérieur -- c'est ce qui fait de document.write
  // un problème de DONNÉES et non de PILE D'APPELS. Le garde qui rend cette
  // promesse OBSERVABLE (`in_pump_`, `reentry_refusals_for_tests()`) arrive
  // avec son producteur, à la tâche 9 : sans document_write(), il n'y a
  // aujourd'hui aucun chemin qui puisse rentrer.
  [[nodiscard]] ParseStatus pump(Interrupt& in);

 private:
  // ⚠️ L'ORDRE DE DÉCLARATION EST CHARGE-PORTANTE : `tok_` tient une référence
  // sur `in_`, donc `in_` se construit d'abord. L'inverser compile et lit un
  // membre non construit.
  InputStream in_;
  Tokenizer tok_;
  TreeBuilder tb_;
  bool tb_stopped_ = false;
  bool done_ = false;
};

}  // namespace sshos::web::html
```

`src/web/html/parser.cpp` :

```cpp
#include "web/html/parser.hpp"

namespace sshos::web::html {

ParseStatus HtmlParser::pump(Interrupt& in) {
  if (done_) return ParseStatus::Done;
  for (;;) {
    Token t;
    switch (tok_.next(t, in)) {
      case Yield::Token:
        // APRÈS `</html>`, LES JETONS SONT ENCORE TIRÉS MAIS PLUS DONNÉS À
        // L'ARBRE : il faut aller jusqu'à l'EofToken pour que le flux se
        // termine, et le tokeniseur reste la seule autorité sur la fin.
        if (!tb_stopped_ && tb_.accept(t) == TreeBuilder::Action::Stop) tb_stopped_ = true;
        break;
      case Yield::NeedInput:
        return ParseStatus::NeedInput;
      case Yield::Interrupted:
        return ParseStatus::Interrupted;
      case Yield::Done:
        done_ = true;
        return ParseStatus::Done;
    }
  }
}

}  // namespace sshos::web::html
```

- [ ] **Étape 44 : le relancer et constater le succès**

`cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_`
Toute la famille `web_html_` doit être verte. Relancer aussi `python3 tools/couches.py --strict` :
`web/html` n'inclut que `web/dom`, `web/text` (pas encore ici) et `web/engine/interrupt.hpp` —
**jamais `page.hpp`** (règle R-C1).

- [ ] **Étape 45 : commiter**

```bash
git add src/web/html/parser.hpp src/web/html/parser.cpp tests/test_web_html.cpp && \
git commit -m "feat(html): le pilote qui tire les jetons et n'est jamais reentre"
```

---

### 2.10 — La liste d'affichage et le mode lecture : un `<p>` devient des rangées

- [ ] **Étape 46 : écrire le test qui échoue**

Créer `tests/test_web_paint.cpp`.

```cpp
#include "web/paint/reading_mode.hpp"

#include <string>
#include <vector>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/interrupt.hpp"
#include "web/html/parser.hpp"
#include "web/paint/display_list.hpp"

using namespace sshos::web;
using namespace sshos::web::paint;

namespace {

// Un document HTML complet -> un Document analysé. Passe par le VRAI
// analyseur, jamais par un arbre monté à la main : un arbre fabriqué par le
// test ne prouverait rien sur les étendues source, qui sont exactement ce que
// col_source et text_in_range() exploitent.
// ⚠️ IL NE PEUT PAS S'APPELER `Page` : `using namespace sshos::web;` rend
// `sshos::web::Page` visible au même endroit, et les deux noms seraient
// AMBIGUS -- une erreur de compilation qu'on met dix minutes à lire.
struct Analysee {
  dom::Document doc;
  dom::Mutation mut{doc};
  html::HtmlParser parser{mut, doc.root()};
  explicit Analysee(const std::string& html) {
    parser.append(html);
    parser.close();
    Interrupt libre;
    while (parser.pump(libre) != html::ParseStatus::Done) {
    }
  }
};

// Le texte d'une rangée de la liste, segments concaténés.
std::string row_text(const DisplayList& l, uint32_t y) {
  std::string out;
  for (const Segment& s : l.row(y).segments) out += s.text;
  return out;
}

}  // namespace

TEST(web_paint_reading_mode_wraps_a_paragraph_at_the_viewport_width) {
  Analysee p("<p>the quick brown fox jumps over the lazy dog</p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 10, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("the quick"));
  CHECK_EQ(row_text(l, 1), std::string("brown fox"));
  CHECK_EQ(row_text(l, 2), std::string("jumps over"));
  CHECK_EQ(row_text(l, 3), std::string("the lazy"));
  CHECK_EQ(row_text(l, 4), std::string("dog"));
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(1));

  // UNE LARGEUR AUTRE DONNE UNE MISE EN PAGE AUTRE, et c'est le seul oracle
  // qui vaille pour un repli : comparer à une constante ne prouve pas que la
  // largeur est LUE.
  DisplayList large;
  CHECK(b.rebuild(p.doc, 60, in, large) == Halt::Done);
  CHECK_EQ(row_text(large, 0), std::string("the quick brown fox jumps over the lazy dog"));
}

TEST(web_paint_reading_mode_puts_a_blank_row_between_two_blocks) {
  Analysee p("<p>un</p><p>deux</p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("un"));
  CHECK_EQ(row_text(l, 1), std::string(""));
  CHECK_EQ(row_text(l, 2), std::string("deux"));
  CHECK_EQ(l.height(), uint32_t(4));   // la rangée vide du second bloc compte
  CHECK_EQ(l.blocks_rebuilt_for_tests(), uint32_t(2));
}

TEST(web_paint_reading_mode_collapses_runs_of_whitespace) {
  // RÈGLE CSS `white-space: normal`, APPLIQUÉE PAR ÉLÉMENT FAUTE DE CASCADE :
  // suites d'espaces, tabulations et retours à la ligne -> un espace unique.
  // Le <pre> qui y échappe est la tâche 8.
  Analysee p("<p>  a\n\n   b\t\tc  </p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("a b c"));
}

TEST(web_paint_reading_mode_ignores_the_head_and_paints_only_the_body) {
  // « style, title, head et ses enfants : RIEN » (§10.3). Sans cette règle, le
  // titre de la page s'imprimerait en tête du document -- ce qu'aucun
  // navigateur ne fait, et ce qu'un lecteur prendrait pour un paragraphe.
  Analysee p("<html><head><title>Titre</title></head><body><p>corps</p></body></html>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("corps"));
  CHECK_EQ(l.height(), uint32_t(2));
}

TEST(web_paint_reading_mode_never_emits_an_empty_block_for_stray_whitespace) {
  // LE RETOUR À LA LIGNE ENTRE DEUX BALISES EST UN NŒUD TEXTE, et il est
  // DIRECTEMENT sous <body>. Sans la coupe des blocs vides, un fichier .html
  // formaté à la main -- c'est-à-dire tous -- gagnerait une rangée vide entre
  // CHAQUE paire de balises.
  Analysee p("<body>\n  <p>un</p>\n  <p>deux</p>\n</body>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("un"));
  CHECK_EQ(row_text(l, 2), std::string("deux"));
  CHECK_EQ(l.height(), uint32_t(4));
}
```

- [ ] **Étape 47 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_paint_`
Attendu : ÉCHEC de compilation — « fatal error: web/paint/reading_mode.hpp: No such file or directory ».

- [ ] **Étape 48 : l'implémentation minimale, la liste**

`src/web/paint/display_list.hpp` — **en-tête seul, aucun `.cpp`** :

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "render/cell.hpp"
#include "web/dom/node.hpp"

namespace sshos::web::paint {

// UN SEGMENT DE TEXTE STYLÉ PORTANT SON DÉCALAGE SOURCE (décision 2).
// `col_source` a EXACTEMENT l'invariant de PlainTextPage::Row::col_offset
// (page.hpp:143-150) : UNE ENTRÉE PAR COLONNE RÉELLEMENT PEINTE, ni plus (une
// cellule sélectionnable et invisible) ni moins. Un glyphe pleine chasse en
// occupe DEUX, portant le même décalage.
struct Segment {
  std::string text;               // UTF-8 assaini : aucun octet de contrôle
  sshos::Style style;             // render/cell.hpp:63, TEL QUEL, pas un second type
  std::vector<size_t> col_source; // colonne -> décalage OCTET du flux décodé
  dom::NodeId node;               // hit-test et clic sur a[href]
};

struct RowLine {
  std::vector<Segment> segments;
};

// UN BLOC : l'unité de reconstruction, et c'est le MÊME découpage qu'une boîte
// de bloc au J4. Ce n'est donc PAS une structure du J2 à jeter.
//
// ⚠️ IL MANQUE `built_at_revision` ET `built_at_cols`, ET C'EST LA TÂCHE 7 QUI
// LES POSE, avec la marque monotone et son oracle O4. Les écrire ici serait
// deux champs ÉCRITS ET JAMAIS LUS -- de la mémoire en écriture seule, le
// défaut que le §15.1 n° 11 juge PIRE qu'une méthode sans appelant.
struct Block {
  dom::NodeId owner;
  std::vector<RowLine> rows;
};

class DisplayList {
 public:
  [[nodiscard]] uint32_t height() const {
    size_t n = 0;
    for (const Block& b : blocks_) n += b.rows.size();
    return static_cast<uint32_t>(n);
  }

  // ⚠️ LA RANGÉE HORS BORNES EST UNE RANGÉE VIDE, JAMAIS UN PLANTAGE : paint()
  // parcourt la fenêtre du viewport, qui dépasse TOUJOURS la fin du document
  // sur une page courte. Le static est LOCAL À LA FONCTION : un objet global
  // non trivial sous src/web/ s'exécuterait dans le DÉMON à chaque démarrage
  // du bureau (CMakeLists.txt:17 globe src/ en récursif).
  [[nodiscard]] const RowLine& row(uint32_t y) const {
    static const RowLine kVide;
    size_t reste = y;
    for (const Block& b : blocks_) {
      if (reste < b.rows.size()) return b.rows[reste];
      reste -= b.rows.size();
    }
    return kVide;
  }

  // LISENT LA LISTE, JAMAIS LA GRILLE (§9 et §12 du maître). Ce sont eux que
  // HtmlPage::text_in_range() et HtmlPage::source_at() appellent.
  // ⚠️ CE N'EST PAS source.substr(a, b-a) : sur `<b>gras</b>` ils rendent
  // « gras », jamais la balise.
  //
  // ⚠️ ORPHELINE DÉCLARÉE N° 13 DU §15.1, ET SON PARAGRAPHE EST RÉÉCRIT, PAS
  // RECOPIÉ. Au J1, `Page::text_in_range()` disait « c'est la contrainte qui
  // force la MISE EN PAGE à conserver la correspondance rangée -> décalage ».
  // Au J2 elle dit autre chose : c'est la contrainte qui force LA LISTE
  // D'AFFICHAGE à porter `col_source` PAR SEGMENT -- une correspondance par
  // rangée ne suffirait plus, puisqu'une rangée porte plusieurs styles et
  // plusieurs nœuds. Premier appelant de production : la sélection, J4 au plus
  // tôt. CE PARAGRAPHE DOIT ÊTRE RETIRÉ ce jour-là.
  [[nodiscard]] std::string text_in_range(size_t a, size_t b) const;
  [[nodiscard]] std::optional<size_t> source_at(uint16_t x, uint32_t abs_row) const;

  // LE CLIC SUR a[href] (décision 4). Rend le NŒUD, pas l'URL : la résolution
  // relative appartient à web/engine, qui a la base.
  // ⚠️ ORPHELINE DÉCLARÉE : `Segment::node` est REMPLI dès cette tâche, donc il
  // lui faut un lecteur -- un champ écrit et non lu serait pire. Son appelant
  // de production est HtmlPage::link_at(), TÂCHE 11. RETIRER CE PARAGRAPHE ALORS.
  [[nodiscard]] dom::NodeId node_at(uint16_t x, uint32_t abs_row) const;

  // FRÈRE EXACT de PlainTextPage::layout_count_for_tests() (page.hpp:135). À
  // cette tâche il vaut le nombre TOTAL de blocs : rien n'est encore
  // incrémental. C'est la TÂCHE 7 qui le rend intéressant, en le faisant
  // retomber à zéro sur une seconde reconstruction sans mutation.
  [[nodiscard]] uint32_t blocks_rebuilt_for_tests() const { return rebuilt_; }

 private:
  friend class ReadingModeBuilder;  // le SEUL écrivain, comme Mutation l'est du DOM
  std::vector<Block> blocks_;
  uint32_t rebuilt_ = 0;
};

}  // namespace sshos::web::paint
```

- [ ] **Étape 49 : l'implémentation minimale, le constructeur**

`src/web/paint/reading_mode.hpp` :

```cpp
#pragma once

#include <cstdint>

#include "web/dom/document.hpp"
#include "web/engine/halt.hpp"
#include "web/engine/interrupt.hpp"
#include "web/paint/display_list.hpp"

namespace sshos::web::paint {

class ReadingModeBuilder {
 public:
  // DOM + LARGEUR -> LISTE D'AFFICHAGE.
  //
  // ⚠️ À CETTE TÂCHE, TOUT EST RECONSTRUIT À CHAQUE APPEL, ET C'EST PROVISOIRE.
  // Le §10.2 INTERDIT le `clear()` dans la version finale : un bloc y est
  // périmé ssi `doc.subtree_modified(owner) > built_at_revision` ou
  // `built_at_cols != cols`. Le piloter par un vidage de liste ferait
  // qu'aucune marque ne serait périmée et que rebuild() ne produirait RIEN --
  // ÉCRAN BLANC AU PREMIER REDIMENSIONNEMENT. Ici il n'y a pas encore de
  // marque (tâche 7), donc pas de piège : reconstruire tout est CORRECT, juste
  // coûteux. ⚠️ LA TÂCHE 7 REMPLACE CE CORPS, elle ne l'ajuste pas, et son cas
  // web_paint_reading_mode_a_width_change_rebuilds_every_block est ce qui
  // l'empêche de retomber dans l'écran blanc.
  //
  // GRAIN DE L'INTERRUPTION : le GLYPHE au rassemblement du texte et la RANGÉE
  // au repli -- exactement les deux grains de wrap_line() (page.cpp), et pour
  // la même raison : ni le bloc seul (un <pre> de 8 Mio est UN bloc) ni le
  // glyphe seul (une page de mille <p> courts) ne borne l'autre forme.
  // ⚠️ SUR in.stopped() ON REND Halt::Stopped EN GARDANT CE QUI EST BÂTI, mais
  // la REPRISE (repartir des blocs encore périmés) attend la tâche 7 : ici la
  // passe suivante recommence. C'est acceptable parce que l'analyse, elle, ne
  // recommence pas -- le document avance à chaque tour, donc un Stop répété ne
  // gèle pas le moteur.
  [[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols,
                             Interrupt& in, DisplayList& out);
};

}  // namespace sshos::web::paint
```

`src/web/paint/reading_mode.cpp` :

```cpp
#include "web/paint/reading_mode.hpp"

#include <algorithm>
#include <string>

#include "common/utf8.hpp"
#include "render/width.hpp"

namespace sshos::web::paint {
namespace {

// MÊME FRONTIÈRE que le premier embranchement de char_width() et que
// PlainTextPage (page.cpp) : C0, DEL et C1. Ne PAS élargir aux marques
// combinantes -- elles aussi de largeur 0, mais légitimes.
bool is_control(char32_t cp) { return cp < 0x20 || (cp >= 0x7F && cp < 0xA0); }
bool is_space(char32_t cp) { return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\f' || cp == '\r'; }

struct Glyph {
  char32_t ch;
  int width;
  size_t offset;  // décalage OCTET dans le flux décodé
};

// RASSEMBLE LE TEXTE D'UN SOUS-ARBRE, ESPACES RÉDUITS.
// ⚠️ LE DÉCALAGE D'UN OCTET DE DONNÉE EST `span.begin + i`, ET CET INVARIANT
// EST CELUI DU CONSTRUCTEUR D'ARBRE : un nœud Text est bâti par append_data()
// à partir de jetons CONTIGUS, et aucune transformation (référence de
// caractère, normalisation de fin de ligne) n'existe encore -- elles arrivent
// à la tâche 5, et c'est LÀ qu'il faudra porter le décalage jeton par jeton.
// ⚠️ CE COMMENTAIRE EST UNE DETTE NOMMÉE, à relire à la tâche 5.
void gather(const dom::Document& doc, dom::NodeId n, std::vector<Glyph>& out,
            bool& espace_en_attente, Interrupt& in) {
  if (in.stopped()) return;
  const std::optional<dom::NodeKind> k = doc.kind(n);
  if (!k) return;
  if (*k == dom::NodeKind::Comment || *k == dom::NodeKind::DocumentType) return;
  if (*k == dom::NodeKind::Element) {
    // `style`, `title` et les enfants du <head> ne peignent RIEN (§10.3). Au
    // J2 la liste est courte parce que le tokeniseur n'a pas encore de
    // RAWTEXT ; la tâche 8 la reprend en même temps que les autres éléments.
    const std::optional<std::string_view> nom = doc.local_name(n);
    if (nom && (*nom == "style" || *nom == "title" || *nom == "script")) return;
    for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
      gather(doc, *c, out, espace_en_attente, in);
      if (in.stopped()) return;
    }
    return;
  }
  if (*k != dom::NodeKind::Text) return;

  const std::string_view d = *doc.data(n);
  const size_t base = doc.span(n)->begin;
  size_t p = 0;
  while (p < d.size()) {
    char32_t cp = 0;
    const size_t used = utf8_decode(d, p, cp);
    const size_t off = base + p;
    p += used;
    if (is_space(cp)) {
      // ESPACES RÉDUITS : une suite entière devient UN espace, et il porte le
      // décalage du PREMIER -- c'est ce qui garde source_at() pointé sur le
      // début de la suite plutôt qu'au milieu.
      if (!espace_en_attente && !out.empty()) {
        espace_en_attente = true;
        out.push_back(Glyph{U' ', 1, off});
      }
      continue;
    }
    espace_en_attente = false;
    if (is_control(cp)) cp = 0xFFFD;
    out.push_back(Glyph{cp, char_width(cp), off});
    // LE DÉCODAGE EST DÉJÀ UNE BOUCLE LONGUE : céder la main ici borne aussi
    // tout ce qui suit, le repli ne travaillant que sur des glyphes déjà
    // décodés. Même ruling que T7-R3 du J1.
    in.poll();
    if (in.stopped()) return;
  }
}

// UN SEGMENT PAR RANGÉE À CETTE TÂCHE : il n'y a pas encore d'emphase en ligne
// (em/strong/code : tâche 8), donc pas de changement de style à l'intérieur
// d'une rangée. Le jour où il y en aura, c'est CE point qui se coupe en
// plusieurs segments -- et col_source est déjà PAR SEGMENT pour ça.
RowLine make_row(const std::vector<Glyph>& g, size_t debut, size_t fin, dom::NodeId owner) {
  Segment s;
  s.node = owner;
  for (size_t i = debut; i < fin; ++i) {
    s.text += encode_utf8(g[i].ch);
    for (int w = 0; w < g[i].width; ++w) s.col_source.push_back(g[i].offset);
  }
  RowLine r;
  if (!s.text.empty()) r.segments.push_back(std::move(s));
  return r;
}

}  // namespace

Halt ReadingModeBuilder::rebuild(const dom::Document& doc, uint16_t cols, Interrupt& in,
                                 DisplayList& out) {
  out.blocks_.clear();
  out.rebuilt_ = 0;
  // UNE LARGEUR NULLE NE DOIT NI BOUCLER NI PLANTER -- même garde-fou que
  // PlainTextPage::layout() (page.cpp:257).
  const uint16_t sc = (cols == 0) ? 1 : cols;

  const dom::NodeId body = doc.body();
  if (!body.valid()) return Halt::Done;   // page vide : une liste vide, pas un plantage

  for (std::optional<dom::NodeId> c = doc.first_child(body); c; c = doc.next_sibling(*c)) {
    if (in.stopped()) return Halt::Stopped;

    std::vector<Glyph> glyphes;
    bool espace = false;
    gather(doc, *c, glyphes, espace, in);
    if (in.stopped()) return Halt::Stopped;
    // ESPACES DE BORD : un bloc réduit à des blancs -- le retour à la ligne
    // entre deux balises d'un fichier formaté à la main -- ne produit AUCUN
    // bloc. Sans cette coupe, tout fichier .html lisible gagnerait une rangée
    // vide entre chaque paire de balises.
    while (!glyphes.empty() && glyphes.front().ch == U' ') glyphes.erase(glyphes.begin());
    while (!glyphes.empty() && glyphes.back().ch == U' ') glyphes.pop_back();
    if (glyphes.empty()) continue;

    Block b;
    b.owner = *c;
    size_t i = 0;
    while (i < glyphes.size()) {
      // REPLI GREEDY SUR LES FRONTIÈRES DE MOTS, coupe brutale si un mot seul
      // dépasse la largeur -- le mode lecture NE PERD JAMAIS DE CONTENU.
      size_t largeur = 0;
      size_t fin = i;
      size_t derniere_coupe = 0;
      while (fin < glyphes.size()) {
        const size_t w = static_cast<size_t>(glyphes[fin].width);
        if (largeur + w > sc) break;
        largeur += w;
        ++fin;
        if (fin < glyphes.size() && glyphes[fin].ch == U' ') derniere_coupe = fin;
      }
      if (fin < glyphes.size() && derniere_coupe > i) fin = derniere_coupe;
      if (fin == i) ++fin;  // un seul glyphe plus large que la rangée : il passe quand même
      b.rows.push_back(make_row(glyphes, i, fin, b.owner));
      i = fin;
      while (i < glyphes.size() && glyphes[i].ch == U' ') ++i;  // l'espace de coupure est absorbé
      in.poll();
      if (in.stopped()) {
        out.blocks_.push_back(std::move(b));
        ++out.rebuilt_;
        return Halt::Stopped;
      }
    }
    // UNE RANGÉE VIDE PAR BLOC, EN QUEUE ET NON EN TÊTE : elle appartient au
    // bloc, donc elle survivra à la reconstruction sélective de la tâche 7
    // sans qu'un séparateur orphelin traîne devant le premier bloc.
    b.rows.push_back(RowLine{});
    out.blocks_.push_back(std::move(b));
    ++out.rebuilt_;
  }
  return Halt::Done;
}

}  // namespace sshos::web::paint
```

- [ ] **Étape 50 : le relancer et constater le succès**

`cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_paint_`
Puis `python3 tools/couches.py --strict` : `web/paint` inclut `web/dom`, `halt.hpp`,
`interrupt.hpp` et `render` — **jamais `web/html`** (arête interdite) ni `page.hpp` (R-C1).

- [ ] **Étape 51 : commiter**

```bash
git add src/web/paint/display_list.hpp src/web/paint/reading_mode.hpp \
        src/web/paint/reading_mode.cpp tests/test_web_paint.cpp && \
git commit -m "feat(paint): un paragraphe devient des rangees, espaces reduits"
```

---

### 2.11 — Ce que la liste sait rendre : le texte sans les balises, la colonne et le nœud

- [ ] **Étape 52 : écrire le test qui échoue**

Ajouter à `tests/test_web_paint.cpp`.

```cpp
TEST(web_paint_text_in_range_skips_the_tags) {
  // ⚠️ CE N'EST PAS source.substr(a, b - a). Sur `<b>gras</b>` la liste rend
  // « gras », JAMAIS la balise -- c'est toute la raison pour laquelle la
  // sélection lira la LISTE et non la source ni la grille. Sur un îlot pixel
  // la grille rendrait un mur de ▀, et sur un « é » décomposé un « e » nu.
  const std::string html = "<p>a<b>gras</b>b</p>";
  Analysee p(html);
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK_EQ(row_text(l, 0), std::string("agrasb"));

  // La plage [0, taille) rend TOUT le texte peint, et rien d'autre.
  CHECK_EQ(l.text_in_range(0, html.size()), std::string("agrasb"));
  // « gras » commence à l'octet 6 de la source (`<p>a<b>` = 7 octets, donc
  // 'g' est à 7) et finit à 11. La balise n'y est pas.
  CHECK_EQ(l.text_in_range(7, 11), std::string("gras"));
  CHECK_EQ(l.text_in_range(11, 7), std::string("gras"));   // bornes échangées : idem
  CHECK_EQ(l.text_in_range(3, 4), std::string("a"));
  CHECK_EQ(l.text_in_range(4, 7), std::string(""));        // que du balisage
  CHECK_EQ(l.text_in_range(0, 0), std::string(""));
}

TEST(web_paint_source_at_is_the_exact_reciprocal_of_the_painted_columns) {
  Analysee p("<p>abc def</p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  // « abc def » commence à l'octet 3.
  CHECK(l.source_at(0, 0) == std::optional<size_t>(3));
  CHECK(l.source_at(2, 0) == std::optional<size_t>(5));
  CHECK(l.source_at(4, 0) == std::optional<size_t>(7));
  // UNE ENTRÉE PAR COLONNE RÉELLEMENT PEINTE, NI PLUS NI MOINS : au-delà du
  // texte il n'y a AUCUNE cellule sélectionnable, sinon on pourrait
  // sélectionner de l'invisible.
  CHECK(!l.source_at(7, 0).has_value());
  CHECK(!l.source_at(0, 99).has_value());

  // ET LE NŒUD, pour le clic de la tâche 11 : c'est le <p>, pas le Document.
  CHECK(l.node_at(0, 0) == *p.doc.first_child(p.doc.body()));
  CHECK(l.node_at(7, 0) == sshos::web::dom::kNullNode);
  CHECK(l.node_at(0, 99) == sshos::web::dom::kNullNode);
}

TEST(web_paint_a_wide_glyph_owns_two_columns_with_the_same_offset) {
  // « 日 » fait DEUX colonnes et TROIS octets. Une entrée de col_source par
  // colonne peinte, les deux portant le même décalage : sans cela,
  // source_at(1, 0) désignerait le caractère SUIVANT, et la sélection du J4
  // copierait un caractère de trop à chaque idéogramme.
  Analysee p("<p>日x</p>");
  DisplayList l;
  ReadingModeBuilder b;
  Interrupt in;
  CHECK(b.rebuild(p.doc, 40, in, l) == Halt::Done);
  CHECK(l.source_at(0, 0) == std::optional<size_t>(3));
  CHECK(l.source_at(1, 0) == std::optional<size_t>(3));
  CHECK(l.source_at(2, 0) == std::optional<size_t>(6));
  CHECK(!l.source_at(3, 0).has_value());
}

TEST(web_paint_reading_mode_stops_when_interrupted) {
  // ⚠️ LE DOCUMENT DOIT DÉPASSER 256 GLYPHES : Interrupt::poll() ne consulte
  // sa source qu'un passage sur kPollInterval. Sous ce seuil, le cas passerait
  // au vert sans avoir rien exercé.
  std::string html = "<p>";
  for (int i = 0; i < 200; ++i) html += "mot ";
  html += "</p><p>second</p>";
  Analysee p(html);
  DisplayList complet;
  ReadingModeBuilder b;
  Interrupt libre;
  CHECK(b.rebuild(p.doc, 20, libre, complet) == Halt::Done);

  DisplayList partiel;
  Interrupt arrete([] { return true; });
  CHECK(b.rebuild(p.doc, 20, arrete, partiel) == Halt::Stopped);
  CHECK(partiel.height() < complet.height());

  // ET LA PASSE SUIVANTE, ARRÊT LEVÉ, DONNE EXACTEMENT LA MÊME CHOSE QU'UNE
  // PASSE JAMAIS INTERROMPUE : c'est ce que le moteur fait (needs_layout reste
  // vrai, interrupt_->reset() avant l'appel, renderer.cpp:435).
  DisplayList repris;
  Interrupt relance;
  CHECK(b.rebuild(p.doc, 20, relance, repris) == Halt::Done);
  CHECK_EQ(repris.height(), complet.height());
  CHECK_EQ(row_text(repris, 0), row_text(complet, 0));
}
```

- [ ] **Étape 53 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_paint_`
Attendu : ÉCHEC de l'édition de liens — « undefined reference to
`sshos::web::paint::DisplayList::text_in_range(unsigned long, unsigned long) const` ». Les trois
méthodes ont été **déclarées** à l'étape 48 et **jamais définies** : tant qu'aucun appelant ne
les nommait, l'édition de liens tenait. Ce rouge-là est exactement le bon.

- [ ] **Étape 54 : l'implémentation minimale**

Compléter `src/web/paint/display_list.hpp` — les trois corps, **en ligne dans l'en-tête**, à la
place des déclarations nues :

```cpp
  [[nodiscard]] std::string text_in_range(size_t a, size_t b) const {
    const size_t lo = (a < b) ? a : b;
    const size_t hi = (a < b) ? b : a;
    std::string out;
    for (const Block& blk : blocks_) {
      for (const RowLine& r : blk.rows) {
        for (const Segment& s : r.segments) {
          // ON PARCOURT LE TEXTE PAR POINT DE CODE EN SUIVANT LA COLONNE :
          // col_source est indexé PAR COLONNE, pas par octet, et un glyphe
          // pleine chasse en occupe deux. Indexer par octet rendrait des
          // décalages faux dès le premier caractère accentué.
          size_t col = 0;
          size_t p = 0;
          while (p < s.text.size() && col < s.col_source.size()) {
            char32_t cp = 0;
            const size_t used = sshos::utf8_decode(s.text, p, cp);
            p += used;
            const size_t off = s.col_source[col];
            if (off >= lo && off < hi) out += sshos::encode_utf8(cp);
            // ⚠️ `col += w`, JAMAIS `++col` : col_source n'a AUCUNE entrée pour
            // un glyphe de largeur 0 (marque combinante), et une entrée par
            // colonne pour un glyphe pleine chasse. Avancer d'un par point de
            // code désynchroniserait la colonne du décalage dès le premier
            // idéogramme -- et la sélection du J4 en hériterait.
            col += static_cast<size_t>(sshos::char_width(cp));
          }
        }
      }
    }
    return out;
  }

  [[nodiscard]] std::optional<size_t> source_at(uint16_t x, uint32_t abs_row) const {
    size_t col = 0;
    for (const Segment& s : row(abs_row).segments) {
      if (x < col + s.col_source.size()) return s.col_source[x - col];
      col += s.col_source.size();
    }
    return std::nullopt;
  }

  [[nodiscard]] dom::NodeId node_at(uint16_t x, uint32_t abs_row) const {
    size_t col = 0;
    for (const Segment& s : row(abs_row).segments) {
      if (x < col + s.col_source.size()) return s.node;
      col += s.col_source.size();
    }
    return dom::kNullNode;
  }
```

et ajouter en tête du fichier les deux inclusions qu'elles exigent :

```cpp
#include "common/utf8.hpp"
#include "render/width.hpp"
```

- [ ] **Étape 55 : le relancer et constater le succès**

`cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_paint_`

**Discrimination :** remplacer `col += char_width(cp);` par `++col` fait tomber
`web_paint_a_wide_glyph_owns_two_columns_with_the_same_offset` ; retirer la coupe des blocs
vides (`if (glyphes.empty()) continue;`) fait tomber
`..._never_emits_an_empty_block_for_stray_whitespace` ; retirer le `if (in.stopped())` du repli
fait tomber `web_paint_reading_mode_stops_when_interrupted`.

- [ ] **Étape 56 : commiter**

```bash
git add src/web/paint/display_list.hpp tests/test_web_paint.cpp && \
git commit -m "feat(paint): le texte sans les balises, la colonne et le noeud"
```

---

### 2.12 — `HtmlPage` : la boucle de production, et `kFeedSlice`

- [ ] **Étape 57 : écrire le test qui échoue**

Créer `tests/test_web_engine.cpp`.

```cpp
#include "web/engine/html_page.hpp"

#include <string>
#include <vector>

#include "common/utf8.hpp"
#include "harness.hpp"
#include "web/engine/interrupt.hpp"
#include "web/engine/make_page.hpp"
#include "web/wire/wire.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

// Le texte d'une rangée de la grille, plages développées -- codepoints EXACTS,
// comme tests/test_web_page.cpp. Recopié plutôt que partagé : un helper commun
// ferait tomber deux fichiers pour un seul défaut.
std::string row_text(const Grid& g, uint16_t y) {
  std::string out;
  for (const WireRow& row : g.rows_data) {
    if (row.y != y) continue;
    for (const WireRun& run : row.runs) {
      for (uint16_t k = 0; k < run.count; ++k) out += encode_utf8(run.ch);
    }
  }
  return out;
}

std::string trim_trailing_spaces(std::string s) {
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s;
}

uint16_t attrs_at(const Grid& g, uint16_t y, uint16_t x) {
  uint16_t col = 0;
  for (const WireRow& row : g.rows_data) {
    if (row.y != y) continue;
    for (const WireRun& run : row.runs) {
      for (uint16_t k = 0; k < run.count; ++k) {
        if (col == x) return run.attrs;
        ++col;
      }
    }
  }
  return 0;
}

}  // namespace

TEST(web_engine_html_page_paints_its_paragraphs) {
  HtmlPage page("<!DOCTYPE html>\n<html><head><title>T</title></head>"
                "<body><p>Premier paragraphe</p><p>Second</p></body></html>",
                Url{});
  Interrupt in;
  CHECK(page.layout(30, in) == Halt::Done);
  CHECK_EQ(page.height(), uint32_t(4));

  Grid g;
  page.paint(g, 0, 4);
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)), std::string("Premier paragraphe"));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 1)), std::string(""));
  CHECK_EQ(trim_trailing_spaces(row_text(g, 2)), std::string("Second"));

  // LA RANGÉE EST TOUJOURS PLEINE, y compris au-delà de la fin du document --
  // même discipline que PlainTextPage::paint() : une rangée courte laisserait
  // le démon deviner ce qu'il y a derrière.
  CHECK_EQ(row_text(g, 3).size(), size_t(30));
  CHECK_EQ(row_text(g, 0).size(), size_t(30));
  CHECK_EQ(attrs_at(g, 0, 0), uint16_t(0));   // aucun style au J2 : la tâche 8 les pose
}

TEST(web_engine_html_page_does_not_relayout_when_only_the_scroll_moves) {
  std::string html = "<body>";
  for (int i = 0; i < 40; ++i) html += "<p>ligne " + std::to_string(i) + "</p>";
  html += "</body>";
  HtmlPage page(html, Url{});
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  const uint32_t h = page.height();
  Grid a;
  page.paint(a, 0, 5);
  Grid b;
  page.paint(b, 10, 5);
  CHECK_EQ(page.height(), h);   // peindre ne remet JAMAIS en page
  CHECK(row_text(a, 0) != row_text(b, 0));
}

TEST(web_engine_html_page_feeds_the_parser_by_slices_and_still_gets_it_right) {
  // ⚠️ LE DOCUMENT DÉPASSE kFeedSlice, DONC LA REPRISE AU MILIEU D'UN JETON EST
  // EXERCÉE EN PRODUCTION, SUR CE CAS. C'est la mitigation de l'orpheline n° 9
  // du §15.1 : la frontière `NeedInput` n'attend pas le réseau du J5a pour
  // être traversée, elle l'est à chaque page.
  std::string html = "<p>";
  for (int i = 0; i < 200; ++i) html += "abcdefgh ";   // > 512 octets, et de loin
  html += "</p><p>apres</p>";
  CHECK(html.size() > HtmlPage::kFeedSlice * 2);

  HtmlPage page(html, Url{});
  Interrupt in;
  CHECK(page.layout(80, in) == Halt::Done);
  Grid g;
  page.paint(g, 0, 3);
  CHECK_EQ(trim_trailing_spaces(row_text(g, 0)).substr(0, 17), std::string("abcdefgh abcdefgh"));

  // ET LE DERNIER BLOC EXISTE : un document tronqué à la dernière tranche
  // serait le mode d'échec le plus discret de toute la boucle.
  const std::string tout = page.text_in_range(SourcePos{0}, SourcePos{html.size()});
  CHECK(tout.find("apres") != std::string::npos);
}

TEST(web_engine_html_page_resumes_a_layout_that_was_stopped) {
  std::string html = "<p>";
  for (int i = 0; i < 300; ++i) html += "mot ";
  html += "</p>";
  HtmlPage page(html, Url{});
  int vues = 0;
  Interrupt in([&] { return ++vues == 1; });
  CHECK(page.layout(20, in) == Halt::Stopped);

  // ⚠️ C'EST CETTE VALEUR DE RETOUR, ET ELLE SEULE, QUI FAIT QUE LE MOTEUR
  // REVIENT : `st.needs_layout = (h != Halt::Done)` (renderer.cpp, tâche 1).
  // Sans elle, le document restait à moitié replié POUR TOUJOURS.
  in.reset();
  const Halt h = page.layout(20, in);
  // La seconde passe va au bout, ou s'arrête encore une fois si la source
  // réarme -- ici elle ne réarme pas, donc Done.
  CHECK(h == Halt::Done);
  CHECK(page.height() > 1);

  HtmlPage temoin(html, Url{});
  Interrupt libre;
  CHECK(temoin.layout(20, libre) == Halt::Done);
  CHECK_EQ(page.height(), temoin.height());
}

TEST(web_engine_html_page_source_at_survives_a_resize) {
  // LE FRÈRE EXACT de web_page_source_at_survives_a_resize (J1) : sans lui, la
  // couverture du J1 aurait RÉGRESSÉ au moment même où PlainTextPage cesse
  // d'être le seul type de page.
  HtmlPage page("<p>alpha beta gamma delta</p>", Url{});
  Interrupt in;
  CHECK(page.layout(11, in) == Halt::Done);
  const std::optional<SourcePos> etroit = page.source_at(0, 1, 0);
  REQUIRE(etroit.has_value());
  CHECK(page.layout(40, in) == Halt::Done);
  const std::optional<SourcePos> large = page.source_at(0, 0, 0);
  REQUIRE(large.has_value());
  CHECK_EQ(large->offset, size_t(3));
  CHECK(etroit->offset > large->offset);
}
```

- [ ] **Étape 58 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_engine_`
Attendu : ÉCHEC de compilation — « fatal error: web/engine/html_page.hpp: No such file or directory ».

- [ ] **Étape 59 : l'implémentation minimale, l'en-tête**

`src/web/engine/html_page.hpp` :

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/halt.hpp"
#include "web/engine/interrupt.hpp"
#include "web/engine/page.hpp"
#include "web/html/parser.hpp"
#include "web/paint/display_list.hpp"
#include "web/paint/reading_mode.hpp"
#include "web/text/decoder.hpp"

namespace sshos::web {

// LE DOCUMENT HTML. Il possède son arbre, son analyseur et sa liste
// d'affichage ; il est le SEUL endroit du moteur qui convertit un `SourcePos`
// en `size_t` et retour (règle R-C2 : aucun type de web/engine n'apparaît dans
// une signature de web/dom ni de web/paint).
//
// ⚠️ PAS DE PARAMÈTRE `charset` À CETTE TÂCHE, ET C'EST VOLONTAIRE : le §5.2
// écrit `HtmlPage(resp.body, resp.charset, base)`, mais `Encoding` n'a qu'une
// valeur ici et `encoding_from_label()` n'existe pas encore. Un paramètre sans
// lecteur serait de la surface morte dans la tâche même qui existe pour donner
// un appelant à tout. LA TÂCHE 3 L'AJOUTE, avec `decide()`, et
// make_page() gagne alors une ligne -- ce changement d'une ligne ÉTANT la
// preuve de l'appelant.
//
// ⚠️ ET LA SIGNATURE FINALE EST FIXÉE DÈS MAINTENANT, pour que les tâches 7, 8
// et 11 s'écrivent contre elle sans la deviner :
//     HtmlPage(std::string source, std::string_view charset_label, Url base);
// Le paramètre s'insère AU MILIEU. `source` et `base` restent PAR VALEUR (les
// deux sont déplacés dans des membres) ; `charset_label` est un string_view
// parce qu'il n'est que recopié dans un std::string membre.
class HtmlPage : public Page {
 public:
  HtmlPage(std::string source, Url base);

  // ⚠️ L'ANALYSE VIT DANS layout(), PAS DANS LE CONSTRUCTEUR ET PAS DANS UNE
  // SECONDE VIRTUELLE `advance()`. Le constructeur n'a pas d'Interrupt
  // (apply_response(), renderer.cpp:219, n'en reçoit pas) : y analyser 8 Mio
  // rendrait le J2 ININTERRUPTIBLE et ferait sauter le budget de 100 ms du
  // §14.3 du maître. Et un second virtuel `advance()` plus un second drapeau
  // `needs_parse` doublerait la machine à états de run() sans rien rendre
  // observable au J2.
  [[nodiscard]] Halt layout(uint16_t cols, Interrupt& in) override;
  void paint(Grid& out, uint32_t scroll, uint16_t rows) const override;
  [[nodiscard]] uint32_t height() const override;
  [[nodiscard]] std::string text_in_range(SourcePos a, SourcePos b) const override;
  [[nodiscard]] std::optional<SourcePos> source_at(uint16_t x, uint16_t y,
                                                   uint32_t scroll) const override;

  // POUR LES CAS QUI VÉRIFIENT L'ARBRE PLUTÔT QUE L'ÉCRAN. Suffixé
  // `_for_tests` par la convention du dépôt : le second passage de
  // balayage.py signale une API `_for_tests` que plus aucun test n'appelle.
  [[nodiscard]] const dom::Document& document_for_tests() const { return doc_; }

  // ⚠️ VALEUR PROVISOIRE, NON MESURÉE, ET DÉCLARÉE TELLE. L'argument de
  // `kScanChunk = 4096` (page.cpp:79) NE SE TRANSPORTE PAS : kScanChunk borne
  // un balayage d'indices, kFeedSlice borne une FRONTIÈRE DE REPRISE, et sa
  // valeur décide de ce que la PRODUCTION exerce. À 4096, une fixture de 300
  // octets ne traverse AUCUNE reprise au milieu d'un nom d'attribut ; à 512,
  // chaque page ordinaire en traverse plusieurs. MESURE À LA TÂCHE 5, au
  // protocole de kMaxFileBytes : dix passes, quatre formes de document,
  // MINIMUM ET MAXIMUM RAPPORTÉS SÉPARÉMENT, et le pire intervalle entre deux
  // consultations d'Interrupt. Un budget se juge sur le MAXIMUM. Question
  // ouverte n° 1 du §18.
  static constexpr size_t kFeedSlice = 512;

 private:
  [[nodiscard]] std::string_view next_slice();

  std::string src_;
  // ⚠️ ORDRE DE DÉCLARATION CHARGE-PORTANT : mut_ tient une référence sur doc_,
  // parser_ une sur mut_. L'inverser compile et lit un membre non construit.
  dom::Document doc_;
  dom::Mutation mut_;
  html::HtmlParser parser_;
  text::Decoder dec_;
  paint::DisplayList list_;
  paint::ReadingModeBuilder builder_;
  size_t fed_ = 0;
  bool parse_done_ = false;
  bool closed_ = false;
  uint16_t cols_ = 0;
};

}  // namespace sshos::web
```

- [ ] **Étape 60 : l'implémentation minimale, le corps**

`src/web/engine/html_page.cpp` :

```cpp
#include "web/engine/html_page.hpp"

#include <algorithm>
#include <utility>

#include "common/utf8.hpp"
#include "render/width.hpp"

namespace sshos::web {
namespace {

// TROISIÈME COPIE DE push_cell DANS CE DÉPÔT, ET ELLE EST DÉCLARÉE COMME
// TELLE : les deux autres vivent anonymes dans web/renderer/renderer.cpp
// (RowBuilder) et web/engine/page.cpp. Les partager exigerait un en-tête neuf
// sous render/ pour trois lignes, et la fusion de plages porte déjà DEUX
// équivalences de mutation déclarées, au même argument (le nombre de plages
// est borné par `cols`, la largeur et le texte sont identiques fusionnés ou
// non). Cette duplication est un CHOIX, pas un oubli ; le jour où une
// quatrième apparaît, c'est l'extraction qu'il faut faire.
void push_cell(WireRow& row, char32_t ch, Color fg, Color bg, uint16_t attrs) {
  if (!row.runs.empty()) {
    WireRun& last = row.runs.back();
    if (last.ch == ch && last.fg == fg && last.bg == bg && last.attrs == attrs &&
        last.count < 0xFFFF) {
      ++last.count;
      return;
    }
  }
  row.runs.push_back(WireRun{ch, fg, bg, attrs, 1});
}

}  // namespace

HtmlPage::HtmlPage(std::string source, Url base)
    : src_(std::move(source)),
      doc_(std::move(base)),
      mut_(doc_),
      parser_(mut_, doc_.root()),
      dec_(text::Encoding::Utf8) {}

std::string_view HtmlPage::next_slice() {
  const size_t n = std::min(kFeedSlice, src_.size() - fed_);
  const std::string_view s(src_.data() + fed_, n);
  fed_ += n;
  return s;
}

Halt HtmlPage::layout(uint16_t cols, Interrupt& in) {
  cols_ = cols;
  while (!parse_done_) {
    switch (parser_.pump(in)) {
      case html::ParseStatus::Done:
        parse_done_ = true;
        break;
      case html::ParseStatus::Interrupted:
        // LE DOCUMENT RESTE À MI-CHEMIN, ET C'EST REPRENABLE : rien n'est
        // jeté, la prochaine passe reprend au même octet.
        return Halt::Stopped;
      case html::ParseStatus::NeedInput:
        // LA TRANCHE SUIVANTE. C'est ce bloc qui rend la reprise au milieu
        // d'un jeton exercée en PRODUCTION, sur chaque page. Au J5a les
        // tranches viennent de la socket : ce bloc ne change pas.
        if (fed_ >= src_.size()) {
          if (!closed_) {
            parser_.append(dec_.finish());
            parser_.close();
            closed_ = true;
          }
          break;
        }
        parser_.append(dec_.decode(next_slice()));
        break;
    }
  }
  // ⚠️ LA TÂCHE 3 INSÈRE ICI `maybe_restart_encoding()` (une seule fois par
  // document, `restarted_`), et la TÂCHE 9 la branche AwaitingScript du
  // switch ci-dessus. Les deux atterrissent dans une boucle qui TOURNE DÉJÀ.
  return builder_.rebuild(doc_, cols, in, list_);
}

void HtmlPage::paint(Grid& out, uint32_t scroll, uint16_t rows) const {
  out.cols = cols_;
  out.rows = rows;
  out.rows_data.clear();

  for (uint16_t y = 0; y < rows; ++y) {
    WireRow wr;
    wr.y = y;
    uint16_t x = 0;
    const uint32_t abs_row = scroll + y;
    // ⚠️ `scroll` EST UN uint32_t, COMME height() ET COMME TabState::scroll :
    // un uint16_t reproduirait le rebouclage silencieux au-delà de la rangée
    // 65 535 que la revue finale du J1 a corrigé (page.hpp:54-62).
    if (abs_row < height()) {
      for (const paint::Segment& s : list_.row(abs_row).segments) {
        size_t p = 0;
        while (p < s.text.size() && x < cols_) {
          char32_t cp = 0;
          const size_t used = utf8_decode(s.text, p, cp);
          p += used;
          const int w = char_width(cp);
          // Largeur 0 (marque combinante) : sautée, EXACTEMENT comme à la
          // construction de la rangée -- render/cell.hpp ne représente pas
          // les graphèmes composés d'un point de code combinant.
          if (w == 0) continue;
          if (x + w > cols_) break;
          push_cell(wr, cp, s.style.fg, s.style.bg, s.style.attrs);
          x = static_cast<uint16_t>(x + w);
        }
      }
    }
    for (; x < cols_; ++x) push_cell(wr, U' ', Color::def(), Color::def(), 0);
    out.rows_data.push_back(std::move(wr));
  }
}

uint32_t HtmlPage::height() const { return list_.height(); }

// LES DEUX CONVERSIONS SourcePos <-> size_t DU MOTEUR, ET ELLES SONT ICI, EN
// UN SEUL ENDROIT (règle R-C2). web/paint ne connaît que des size_t nus.
std::string HtmlPage::text_in_range(SourcePos a, SourcePos b) const {
  return list_.text_in_range(a.offset, b.offset);
}

std::optional<SourcePos> HtmlPage::source_at(uint16_t x, uint16_t y, uint32_t scroll) const {
  const std::optional<size_t> off = list_.source_at(x, scroll + y);
  if (!off) return std::nullopt;
  return SourcePos{*off};
}

}  // namespace sshos::web
```

- [ ] **Étape 61 : le relancer et constater le succès**

`cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_engine_html_page`

**Discrimination :** remplacer `return Halt::Stopped;` par `break;` dans la branche
`Interrupted` fait boucler `web_engine_html_page_resumes_a_layout_that_was_stopped` jusqu'au
délai du harnais (c'est un rouge, et c'est le bon) ; retirer le garde `closed_` fait rappeler
`dec_.finish()` et `parser_.close()` à chaque tour — inoffensif aujourd'hui, **garde NON
DISCRIMINÉE, à déclarer telle** ; retirer `parser_.append(dec_.finish());` fait tomber
`..._feeds_the_parser_by_slices_and_still_gets_it_right` sur un document se terminant par un
caractère accentué (l'ajouter à la fixture si le retrait ne mord pas).

- [ ] **Étape 62 : commiter**

```bash
git add src/web/engine/html_page.hpp src/web/engine/html_page.cpp tests/test_web_engine.cpp && \
git commit -m "feat(engine): la page html, sa boucle d'analyse et sa peinture"
```

---

### 2.13 — `make_page()` et la branche d'`apply_response()` : `resp.mime` a enfin un lecteur

- [ ] **Étape 63 : écrire le test qui échoue**

Ajouter à `tests/test_web_engine.cpp`.

```cpp
namespace {

Response reponse(const std::string& mime, const std::string& corps) {
  Response r;
  r.id = 1;
  r.ok = true;
  r.mime = mime;
  r.body = corps;
  return r;
}

// Le premier caractère peint : c'est le SEUL oracle qui distingue vraiment les
// deux types de page, parce qu'un HtmlPage sur du HTML ne peint pas les
// balises et qu'un PlainTextPage les peint TOUTES.
std::string premiere_rangee(Page& p, uint16_t cols) {
  Interrupt in;
  CHECK(p.layout(cols, in) == Halt::Done);
  Grid g;
  p.paint(g, 0, 1);
  return trim_trailing_spaces(row_text(g, 0));
}

}  // namespace

TEST(web_engine_make_page_reads_the_mime_type) {
  // ⚠️ AVANT CETTE TÂCHE, `resp.mime` N'AVAIT AUCUN LECTEUR DANS TOUT LE DÉPÔT
  // -- écrit à loader.cpp:229 et :264, lu nulle part. C'est ce cas-ci, et le
  // suivant, qui le lui donnent.
  const Url base;
  const std::string corps = "<p>bonjour</p>";
  std::unique_ptr<Page> html = make_page(reponse("text/html", corps), base);
  REQUIRE(html != nullptr);
  CHECK_EQ(premiere_rangee(*html, 40), std::string("bonjour"));

  std::unique_ptr<Page> texte = make_page(reponse("text/plain", corps), base);
  REQUIRE(texte != nullptr);
  CHECK_EQ(premiere_rangee(*texte, 40), std::string("<p>bonjour</p>"));

  // TOUT LE RESTE EST DU TEXTE BRUT, comme au J1 -- jamais une page vide,
  // jamais un refus.
  std::unique_ptr<Page> inconnu = make_page(reponse("application/x-truc", corps), base);
  REQUIRE(inconnu != nullptr);
  CHECK_EQ(premiere_rangee(*inconnu, 40), std::string("<p>bonjour</p>"));
}

TEST(web_engine_make_page_ignores_the_mime_parameters_and_the_case) {
  // ⚠️ load_data_url() MET TOUT L'EN-TÊTE DANS `mime` (loader.cpp:264), donc
  // `data:text/html;charset=utf-8,...` arrive comme « text/html;charset=utf-8 ».
  // Comparer la chaîne entière ferait qu'une data: url en HTML s'afficherait
  // en TEXTE BRUT -- et c'est exactement la forme que les cas de
  // test_web_renderer.cpp emploient le plus.
  const Url base;
  const std::string corps = "<p>ici</p>";
  for (const char* type : {"text/html;charset=utf-8", "TEXT/HTML", " text/html ",
                           "Text/Html; charset=UTF-8"}) {
    std::unique_ptr<Page> p = make_page(reponse(type, corps), base);
    REQUIRE(p != nullptr);
    CHECK_EQ(premiere_rangee(*p, 40), std::string("ici"));
  }
}

TEST(web_engine_make_page_keeps_the_named_error_page) {
  // LA BRANCHE D'ERREUR DU J1, INCHANGÉE AU CARACTÈRE PRÈS : `resp.error` EST
  // peinte, jamais avalée -- une page qui échoue DOIT dire pourquoi. Elle vit
  // ICI plutôt que chez l'appelant parce que make_page() est LE point de
  // branchement, et le seul : deux endroits qui décident quelle page
  // construire, c'est le second qu'on oublie de brancher.
  Response r;
  r.id = 2;
  r.ok = false;
  r.mime = "text/html";
  r.error = "fichier introuvable";
  std::unique_ptr<Page> p = make_page(r, Url{});
  REQUIRE(p != nullptr);
  CHECK_EQ(premiere_rangee(*p, 40), std::string("Erreur : fichier introuvable"));
}
```

Et le cas de bout en bout, dans `tests/test_web_renderer.cpp` — **c'est le critère de fin de la
tâche 2** :

```cpp
// ⚠️ LE CAS QUI DÉFINIT LA TÂCHE 2 : un .html sur le disque, ouvert par le VRAI
// moteur, et ses paragraphes à l'écran. Il passe par Navigate -> parse_url ->
// Loader::start -> Loader::poll -> apply_response -> make_page -> HtmlPage ->
// layout -> paint -> encode. Aucun maillon simulé.
TEST(web_renderer_opens_an_html_file_and_shows_its_paragraphs) {
  TempFile fichier("termos_j2_page.html",
                   "<!DOCTYPE html>\n<html><head><title>T</title></head>\n"
                   "<body>\n  <p>Premier paragraphe</p>\n  <p>Second</p>\n</body></html>\n");
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}},
      ToEngine{Navigate{0, "file://" + fichier.path}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK_EQ(non_space(row_text(*g, 0)), std::string("Premierparagraphe"));
  CHECK_EQ(row_text(*g, 2).find("Second"), size_t(0));

  // ET LES BALISES NE SONT NULLE PART À L'ÉCRAN : c'est ce qui distingue une
  // page ANALYSÉE d'un fichier affiché tel quel, et c'est la moitié de
  // l'assertion qu'un plan oublie.
  for (uint16_t y = 0; y < 10; ++y) {
    CHECK(row_text(*g, y).find('<') == std::string::npos);
  }
}
```

⚠️ `non_space()` existe déjà dans `tests/test_web_renderer.cpp` (utilisée par
`web_renderer_rewraps_when_the_viewport_narrows`) ; `TempFile`, `request_bytes`,
`decode_back`, `first_grid` et `row_text` aussi. **Ne pas en écrire de seconds.**

- [ ] **Étape 64 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_engine_make_page`
Attendu : ÉCHEC de compilation — « fatal error: web/engine/make_page.hpp: No such file or directory ».
Puis, une fois `make_page.hpp` écrit mais `apply_response()` intact :
`./build-release/termos_tests web_renderer_opens_an_html_file` échoue avec
« CHECK_EQ(non_space(row_text(*g, 0)), ...) obtenu = "<!DOCTYPEhtml>" » — le moteur peint encore
le fichier tel quel.

- [ ] **Étape 65 : l'implémentation minimale**

`src/web/engine/make_page.hpp` :

```cpp
#pragma once

#include <memory>

#include "web/engine/page.hpp"
#include "web/loader/loader.hpp"
#include "web/url/url.hpp"

namespace sshos::web {

// LE POINT DE BRANCHEMENT DU J2, ET LE SEUL. `apply_response()`
// (web/renderer/renderer.cpp:219-229) construisait TOUJOURS une PlainTextPage
// (l. 224) et IGNORAIT `resp.mime`, qui n'avait AUCUN lecteur dans tout le
// dépôt -- écrit à loader.cpp:229 et :264, lu nulle part. C'est ce
// changement-là, et lui seul, qui donne un appelant de production à TOUT le
// reste du jalon.
//
// ⚠️ LA BASE EST UN ARGUMENT, PAS UN CHAMP DE `Response`. `Response` N'A PAS de
// `final_url` (vérifié, loader.hpp:27-34 : id, ok, mime, charset, body, error),
// et il n'y a aucune redirection au J2. La base vient donc de l'appelant, qui
// la tient déjà : `TabState::current_url` (renderer.hpp:79). Au J5a, quand une
// redirection fera diverger l'URL demandée de l'URL finale, c'est `Response`
// qui gagnera `final_url` et `apply_response()` qui le passera ICI --
// l'argument est déjà en place, et c'est tout l'intérêt de ne pas l'avoir pris
// dans le corps.
//
//   !resp.ok      -> PlainTextPage("Erreur : " + resp.error)
//   « text/html » -> HtmlPage(resp.body, base)
//   tout le reste -> PlainTextPage(resp.body)
//
// Le type de média est comparé SANS SES PARAMÈTRES, SANS CASSE et SANS BLANCS
// DE BORD : load_data_url() met tout l'en-tête dans `mime` (loader.cpp:264),
// donc `data:text/html;charset=utf-8,...` arrive comme « text/html;charset=utf-8 ».
[[nodiscard]] std::unique_ptr<Page> make_page(const Response& resp, const Url& base);

}  // namespace sshos::web
```

`src/web/engine/make_page.cpp` :

```cpp
#include "web/engine/make_page.hpp"

#include <string>

#include "web/engine/html_page.hpp"

namespace sshos::web {
namespace {

// Le type de média NU : sans paramètres, sans blancs de bord, en minuscules
// ASCII. Écrit ici plutôt que réutilisé depuis web/loader : `ci_equals()` y
// vit dans un espace de noms ANONYME (loader.cpp:32), donc inatteignable, et
// l'exposer serait élargir la surface publique du chargeur pour un appelant.
std::string type_nu(std::string_view mime) {
  size_t fin = mime.find(';');
  if (fin == std::string_view::npos) fin = mime.size();
  size_t debut = 0;
  while (debut < fin && (mime[debut] == ' ' || mime[debut] == '\t')) ++debut;
  while (fin > debut && (mime[fin - 1] == ' ' || mime[fin - 1] == '\t')) --fin;
  std::string out(mime.substr(debut, fin - debut));
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
  }
  return out;
}

}  // namespace

std::unique_ptr<Page> make_page(const Response& resp, const Url& base) {
  if (!resp.ok) return std::make_unique<PlainTextPage>("Erreur : " + resp.error);
  if (type_nu(resp.mime) == "text/html") {
    // ⚠️ LA TÂCHE 3 AJOUTE ICI `resp.charset` : HtmlPage(resp.body,
    // resp.charset, base). Une ligne, et elle EST la preuve de l'appelant du
    // décodeur multi-encodages.
    return std::make_unique<HtmlPage>(resp.body, base);
  }
  return std::make_unique<PlainTextPage>(resp.body);
}

}  // namespace sshos::web
```

`src/web/renderer/renderer.cpp` — ajouter l'inclusion à côté des autres `web/engine` :

```cpp
#include "web/engine/make_page.hpp"
```

et, dans `apply_response()`, remplacer la ligne 224 :

```cpp
    st.pending_request.reset();
    // LE BRANCHEMENT. `st.current_url` est l'URL DEMANDÉE, et c'est la base du
    // document : les deux sont égales au J2 (aucune redirection) et divergeront
    // au J5a, où `Response` gagnera `final_url`.
    const Url base = st.current_url.value_or(Url{});
    st.page = make_page(resp, base);
    st.scroll = 0;
    st.needs_layout = true;
    return;
```

- [ ] **Étape 66 : le relancer et constater le succès**

```
cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests
```

**La suite ENTIÈRE, pas seulement `web_`** : c'est ici que les cas du J1 sur `data:text/html`
changent de type de page. ⚠️ **Vérifier un par un** les cas de `tests/test_web_renderer.cpp` qui
naviguent vers une URL `text/html` et assèrent un contenu **brut** : ils doivent être **relus et
corrigés en connaissance de cause**, jamais « ajustés jusqu'au vert ». Le J1 en a quatre qui
assèrent `mime` (`test_web_loader.cpp:119`, `:189`, `:202`, `:425`) — ceux-là ne bougent pas,
`make_page()` ne touche pas au chargeur.

Puis, dans l'ordre :
1. `python3 tools/couches.py --strict` — les onze arêtes du §4.3, R-C1 et R-C2 ;
2. `python3 tools/atteignabilite.py` (tâche 0) — la liste des orphelines doit être
   **exactement** celle déclarée à l'étape 68, ni plus ni moins ;
3. la suite sous **ASan/UBSan** ;
4. `nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep web` — **aucune sortie**.

- [ ] **Étape 67 : commiter**

```bash
git add src/web/engine/make_page.hpp src/web/engine/make_page.cpp \
        src/web/renderer/renderer.cpp tests/test_web_engine.cpp tests/test_web_renderer.cpp && \
git commit -m "feat(engine): resp.mime a un lecteur, et une page html s'affiche"
```

---

### 2.14 — Le rapport de tâche : ce qui est déclaré, ce qui n'est pas discriminé

- [ ] **Étape 68 : écrire le rapport, et la campagne de mutation**

Le rapport de la tâche 2 porte **quatre sections**, et aucune n'est facultative.

**a) Les orphelines déclarées livrées par cette tâche**, à recompter contre
`tools/atteignabilite.py` — treize entrées attendues au §15.1, dont **huit** naissent ici :

| Ce qui est éteint | Fichier | Futur appelant |
|---|---|---|
| `Mutation::set_data()` | `web/dom/mutation.hpp` | `DomHost::set_property`, tâche 10 (n° 5) |
| `Mutation::destroy()` | `web/dom/mutation.hpp` | ramasse-miettes de `web/bind`, J3 (n° 6) |
| La branche `before != kNullNode` d'`insert_before()` | `web/dom/mutation.cpp` | `DomHost`, tâche 10 (n° 7) |
| `Mutation::remove()`, `clear_children()` | `web/dom/mutation.hpp` | redémarrage d'encodage, **tâche 3** |
| `Document::head()`, `element_by_id()`, `title()`, `base_url()` | `web/dom/document.hpp` | tâche 11 |
| `Document::doctype()`, `doctype_public_id()`, `doctype_system_id()` | `web/dom/document.hpp` | mode quirks, J4 (n° 11) |
| `DisplayList::text_in_range()`, `source_at()` | `web/paint/display_list.hpp` | la sélection, J4 (n° 13) |
| `DisplayList::node_at()` | `web/paint/display_list.hpp` | `HtmlPage::link_at()`, tâche 11 |

⚠️ **`tools/balayage.py` NE VERRA RIEN DE CETTE LISTE** : il indexe par nom NU, sans portée, et
`next`, `append`, `close`, `pos`, `peek`, `remove`, `destroy`, `data`, `parent`, `span`, `title`
ont **tous** des homonymes appelés ailleurs dans `src/`. **Ne pas lire son silence comme une
preuve d'appelant.** Le filet est `atteignabilite.py`, et lui seul.

**b) Les gardes NON discriminées**, déclarées telles plutôt que couvertes par un cas
complaisant :

- `if (s.gen == 0) s.gen = 1;` (deux occurrences, `mutation.cpp`) — il faudrait 2³²
  destructions du même créneau ;
- `closed_` dans `HtmlPage::layout()` — son retrait est inoffensif aujourd'hui ;
- **et toute autre trouvée en exécutant réellement les tables de discrimination des étapes 8,
  13, 19, 24, 34, 39, 55 et 61.** Chaque garde y est retirée pour de vrai, la suite relancée
  **dix à vingt fois** — une exécution unique ne distingue pas « discriminant » de
  « discriminant une fois sur deux ».

**c) Les mesures**, chiffrées, jamais estimées :

- la durée et la mémoire de `web_dom_the_node_ceiling_turns_creation_into_a_refusal` ;
- la durée de la suite `web_` complète, en Release **et** sous ASan ;
- ⚠️ **`kFeedSlice = 512` reste NON MESURÉE et doit être rapportée comme telle** : sa mesure
  est la tâche 5, au protocole de `kMaxFileBytes` (dix passes, minimum **et** maximum
  rapportés séparément). Ne pas la citer comme un fait ; le premier relevé de `kMaxFileBytes`
  avait gravé « 230,0 ms » alors que c'était du bruit.

**d) La campagne de mutation** — dans `/var/tmp`, **jamais `/tmp`** (tmpfs de 2,7 Go déjà rempli
une fois), restauration par `copyfile` + `os.utime` explicite, **jamais `shutil.copy2`** qui
préserve la mtime et laisse le binaire muté en silence :

```
# FILES = ["src/web/dom/mutation.cpp", "src/web/html/tokenizer.cpp",
#          "src/web/html/tree_builder.cpp", "src/web/paint/reading_mode.cpp",
#          "src/web/text/decoder.cpp", "src/web/engine/make_page.cpp"]
# FILTERS = ["web_dom_", "web_html_", "web_text_", "web_paint_", "web_engine_",
#            "web_renderer_"]
#
# PRÉDICTION, À CONFRONTER AU RELEVÉ : taux de mise à mort proche de 100 % dans
# tokenizer.cpp (muter une transition DOIT être mordu par le cas de découpage),
# et BAS dans tree_builder.cpp -- la récupération d'erreur pragmatique a des
# branches équivalentes par construction. C'est là que les survivantes
# enseigneront quelque chose ; les y attendre évite de conclure trop vite que
# la couverture est mauvaise.
```

- [ ] **Étape 69 : commiter le rapport**

```bash
git add docs/superpowers/ && \
git commit -m "docs(j2): rapport de la tache 2, les huit orphelines et les gardes non discriminees"
```

---

## Tâche 3 : `web/text` complet — windows-1252, le BOM, `decide()`, et le redémarrage d'encodage

**Pourquoi maintenant, juste après le squelette.** La tâche 2 a livré `web/text` en « UTF-8
seul », et le squelette affiche déjà des paragraphes. Tant que le décodeur n'a qu'un encodage,
`Decoder::encoding()` n'a **aucun producteur de deuxième valeur**, `decide()` n'a rien à
décider, et `Response::charset` reste le champ écrit nulle part qu'il était au J1. Cette tâche
est aussi la seule du jalon qui donne au **redémarrage d'encodage** — le `document.open()` du
J2 — ses appelants de production : `Mutation::remove()`, `Mutation::clear_children()` et
`Document::alive()` cessent d'être des orphelines.

**Fichiers :**
- Créer : `src/web/text/sniff.hpp`, `src/web/text/sniff.cpp`
- Modifier : `src/web/text/encoding.hpp` (ajout de `windows1252_high()`), `src/web/text/encoding.cpp` (la table des étiquettes de la norme)
- Modifier : `src/web/text/decoder.hpp` (les trois membres), `src/web/text/decoder.cpp` (la branche windows-1252, le BOM, `finish()`)
- Modifier : `src/web/loader/loader.cpp:228-230` (`load_file` écrit `charset` depuis le BOM) et `src/web/loader/loader.cpp:255-264` (`load_data_url` sort `;charset=` de `mime`)
- Modifier : `src/web/html/tree_builder.hpp`, `src/web/html/tree_builder.cpp` (`discovered_encoding()`)
- Modifier : `src/web/html/parser.hpp` (`tree_builder()`, l'accesseur que le redémarrage exige)
- Modifier : `src/web/engine/html_page.hpp`, `src/web/engine/html_page.cpp` (`maybe_restart_encoding()`, `restart_with()`, `restarted_`, le paramètre `charset_label`)
- Modifier : `src/web/engine/make_page.cpp` — **la ligne qui EST la preuve de l'appelant**
- Test : `tests/test_web_text.cpp`, `tests/test_web_loader.cpp`, `tests/test_web_html.cpp`, `tests/test_web_page.cpp`, `tests/test_web_engine.cpp`

> ⚠️ **Où déposer les cas de `HtmlPage`.** Ils vont dans `tests/test_web_page.cpp`, le fichier de
> la famille `Page` depuis le J1, sous le préfixe `web_page_html_`. Si la tâche 2 a créé un
> fichier propre à `HtmlPage`, les y déposer : le nom du fichier ne change rien, **seul le
> préfixe `web_` compte** pour `./build-release/termos_tests web_`. Ce qui compte, en revanche,
> c'est que le fichier soit **à plat dans `tests/`** — le glob de `CMakeLists.txt:26` n'est
> **pas** récursif et un `tests/web/…` serait ignoré en silence, suite verte et cas inexistant.

**Interfaces :**

- **Consomme** (tâche 2, sauf mention) :

```cpp
// src/web/text/encoding.hpp                       -- tâche 2
namespace sshos::web::text {
enum class Encoding : uint8_t { Utf8, Windows1252 };
[[nodiscard]] std::optional<Encoding> encoding_from_label(std::string_view label);
[[nodiscard]] std::string_view label_of(Encoding e);
}

// src/web/text/decoder.hpp                        -- tâche 2
class Decoder {
 public:
  explicit Decoder(Encoding e);
  [[nodiscard]] Encoding encoding() const;
  [[nodiscard]] std::string decode(std::string_view bytes);
  [[nodiscard]] std::string finish();
};

// src/web/dom/mutation.hpp                        -- tâche 2
[[nodiscard]] bool remove(NodeId child);
void clear_children(NodeId parent);

// src/web/dom/document.hpp                        -- tâche 2
[[nodiscard]] NodeId root() const;
[[nodiscard]] bool alive(NodeId n) const;
[[nodiscard]] std::optional<NodeId> first_child(NodeId n) const;

// src/web/html/parser.hpp                         -- tâche 2
enum class ParseStatus : uint8_t { Done, NeedInput, Interrupted };   // TROIS valeurs
HtmlParser(dom::Mutation& mut, dom::NodeId document_root);
void append(std::string_view utf8);
void close();
[[nodiscard]] ParseStatus pump(Interrupt& in);
// ⚠️ NI `resume_after_script()` NI `ParseStatus::AwaitingScript` N'EXISTENT ICI :
// ils naissent à la tâche 9, avec `Action::RunScript` qui les produit. Aucun cas
// ni aucun helper de cette tâche ne doit les nommer -- avec un ParseStatus à
// trois valeurs, `s == ParseStatus::AwaitingScript` est une erreur de
// compilation, pas un chemin mort.

// src/web/html/tokenizer.hpp                      -- tâche 2
struct Attribute { std::string name, value; };
struct StartTagToken { std::string name; std::vector<Attribute> attrs;
                       bool self_closing = false; size_t offset = 0, end = 0; };

// src/web/loader/loader.hpp                       -- J1, vérifié loader.hpp:27-34
struct Response { RequestId id; bool ok; std::string mime, charset, body, error; };

// src/web/engine/halt.hpp                         -- tâche 1
enum class Halt : uint8_t { Done, Stopped };
```

- **Produit** (les tâches 4, 5, 6, 8 et 9 en dépendent) :

```cpp
// src/web/text/encoding.hpp
// L'IMAGE DES 32 POSITIONS HAUTES DE windows-1252, 0x80..0x9F. DEUX APPELANTS
// RÉELS, ET C'EST POURQUOI ELLE EST PUBLIQUE : Decoder::decode() ici, et
// l'état NumericCharacterReferenceEnd du tokeniseur (tâche 5), dont la norme
// exige EXACTEMENT ce remplacement pour &#128; -> U+20AC. Deux tables auraient
// divergé.
[[nodiscard]] char32_t windows1252_high(uint8_t byte);

// src/web/text/sniff.hpp
inline constexpr size_t kSniffBytes = 1024;
[[nodiscard]] std::optional<Encoding> bom(std::string_view head);
[[nodiscard]] Encoding decide(std::string_view head, std::string_view transport_label);
// L'ÉTIQUETTE PORTÉE PAR UN <meta>, VUE À TRAVERS UN ACCESSEUR D'ATTRIBUT.
// ⚠️ LA SIGNATURE EST UN std::function ET C'EST LA RÈGLE DE COUCHES QUI LA
// DÉCIDE : le second appelant est TreeBuilder::accept(), qui tient des
// html::Attribute -- et l'arête web/text -> web/html est INTERDITE (§4.3).
// Sans cet accesseur, la règle « charset, sinon http-equiv+content » serait
// écrite deux fois, dans deux modules, et divergerait au premier correctif.
[[nodiscard]] std::optional<Encoding> encoding_of_meta(
    const std::function<std::string_view(std::string_view)>& attr);

// src/web/html/tree_builder.hpp
[[nodiscard]] std::optional<text::Encoding> discovered_encoding() const;

// src/web/html/parser.hpp
// L'ACCESSEUR QUE LE REDÉMARRAGE EXIGE, et il naît ICI parce que c'est ici
// qu'il gagne son appelant de production : HtmlPage::maybe_restart_encoding().
// La tâche 2 le renvoyait ici sans que personne ne l'écrive.
[[nodiscard]] const TreeBuilder& tree_builder() const;   // { return tb_; }

// src/web/engine/html_page.hpp
// ⚠️ LE CONSTRUCTEUR GAGNE SON PARAMÈTRE DU MILIEU, ET C'EST SA FORME
// DÉFINITIVE : les tâches 7, 8 et 11 s'écrivent contre celle-ci.
HtmlPage(std::string source, std::string_view charset_label, Url base);
[[nodiscard]] size_t encoding_restarts_for_tests() const;
[[nodiscard]] size_t source_size_for_tests() const;   // src_.size(), pour text_in_range()
```

- [ ] **Étape 1 : écrire les tests qui échouent**

```cpp
// tests/test_web_text.cpp -- ajouts

TEST(web_text_the_four_legacy_labels_are_windows_1252) {
  // LA RAISON D'ÊTRE DU SECOND ENCODAGE (décision 3) : la norme Encoding
  // mappe ces quatre-là sur windows-1252, et une page qui déclare l'une des
  // quatre est une page ORDINAIRE, pas un cas tordu.
  for (const char* l : {"iso-8859-1", "latin1", "us-ascii", "ascii"}) {
    const auto e = text::encoding_from_label(l);
    REQUIRE(e.has_value());
    CHECK(*e == text::Encoding::Windows1252);
  }
  CHECK_EQ(std::string(text::label_of(text::Encoding::Windows1252)), std::string("windows-1252"));
  CHECK_EQ(std::string(text::label_of(text::Encoding::Utf8)), std::string("UTF-8"));
}

TEST(web_text_a_label_is_trimmed_and_case_folded) {
  const auto e = text::encoding_from_label("  \t UTF-8 \n ");
  REQUIRE(e.has_value());
  CHECK(*e == text::Encoding::Utf8);
  CHECK(!text::encoding_from_label("shift_jis").has_value());   // satellite J5a
  CHECK(!text::encoding_from_label("").has_value());
}

TEST(web_text_windows1252_maps_its_thirty_two_high_positions) {
  CHECK_EQ(text::windows1252_high(0x80), U'€');   // €
  CHECK_EQ(text::windows1252_high(0x92), U'’');   // apostrophe typographique
  CHECK_EQ(text::windows1252_high(0x9F), U'Ÿ');   // Ÿ
  // LES CINQ POSITIONS « NON ASSIGNÉES » DE LA PAGE DE CODE PORTENT, DANS
  // L'INDEX DE LA NORME ENCODING, LES CONTRÔLES C1 HOMONYMES. Un U+FFFD ici
  // serait une invention, et c'est ce qui donne son sens à « windows-1252 ne
  // peut pas échouer ».
  for (const uint8_t b : {0x81, 0x8D, 0x8F, 0x90, 0x9D}) {
    CHECK_EQ(text::windows1252_high(b), static_cast<char32_t>(b));
  }
}

TEST(web_text_windows1252_never_produces_a_replacement) {
  std::string tous;
  for (int b = 0; b < 256; ++b) tous += static_cast<char>(b);
  text::Decoder d(text::Encoding::Windows1252);
  const std::string out = d.decode(tous);
  CHECK(out.find("\xEF\xBF\xBD") == std::string::npos);
  CHECK(d.finish().empty());
}

TEST(web_text_windows1252_reads_an_accented_page) {
  text::Decoder d(text::Encoding::Windows1252);
  // « Éditée » en windows-1252 : C9 64 69 74 E9 65
  CHECK_EQ(d.decode("\xC9\x64\x69\x74\xE9\x65"), std::string("Éditée"));
}

TEST(web_text_the_decoder_keeps_a_sequence_cut_by_a_slice) {
  // LA RAISON D'ÊTRE DE LA REPRISE : kFeedSlice coupe au milieu d'une séquence
  // dès la première page accentuée, et un décodeur sans état rendrait deux
  // U+FFFD -- silencieusement, et seulement sur certaines découpes.
  const std::string src = "a\xE2\x82\xACb";   // a € b
  for (size_t coupe = 1; coupe < src.size(); ++coupe) {
    text::Decoder d(text::Encoding::Utf8);
    std::string out = d.decode(std::string_view(src).substr(0, coupe));
    out += d.decode(std::string_view(src).substr(coupe));
    out += d.finish();
    CHECK_EQ(out, std::string("a€b"));
  }
}

TEST(web_text_finish_flushes_a_truncated_sequence_as_one_replacement) {
  text::Decoder d(text::Encoding::Utf8);
  CHECK_EQ(d.decode("ab\xE2\x82"), std::string("ab"));
  CHECK_EQ(d.finish(), std::string("\xEF\xBF\xBD"));
  CHECK_EQ(d.finish(), std::string(""));   // vider deux fois ne rend rien de plus
}

TEST(web_text_a_leading_bom_is_stripped_once_and_only_once) {
  text::Decoder d(text::Encoding::Utf8);
  // Le BOM en tête part ; un U+FEFF plus loin dans le document RESTE : la
  // norme n'en retire qu'un, en tête, et le second est un caractère ordinaire.
  CHECK_EQ(d.decode("\xEF\xBB\xBFsalut\xEF\xBB\xBF"), std::string("salut\xEF\xBB\xBF"));
}

TEST(web_text_a_bom_split_across_two_slices_is_still_stripped) {
  text::Decoder d(text::Encoding::Utf8);
  std::string out = d.decode("\xEF\xBB");
  out += d.decode("\xBFsalut");
  out += d.finish();
  CHECK_EQ(out, std::string("salut"));
}

TEST(web_text_bom_beats_a_contrary_transport_label) {
  // ORDRE DE LA NORME, ET LE BOM GAGNE TOUJOURS -- même contre un transport
  // qui dit le contraire, même contre un <meta> contraire.
  CHECK(text::decide("\xEF\xBB\xBF<html>", "windows-1252") == text::Encoding::Utf8);
  const auto b = text::bom("\xEF\xBB\xBF");
  REQUIRE(b.has_value());
  CHECK(*b == text::Encoding::Utf8);
  // ⚠️ FF FE ET FE FF NE SONT PAS DES ENCODAGES DE CE MOTEUR : les deux UTF-16
  // appartiennent au satellite du J5a. Rendre nullopt (et non « UTF-8 ») est
  // une DÉCLARATION, pas un oubli -- la page sera lue en UTF-8 et sera
  // illisible, ce qui est visible, alors qu'un repli silencieux ne l'est pas.
  CHECK(!text::bom("\xFF\xFE<").has_value());
  CHECK(!text::bom("\xFE\xFF<").has_value());
}

TEST(web_text_the_transport_label_beats_a_meta) {
  const std::string doc = "<meta charset=\"utf-8\"><p>x</p>";
  CHECK(text::decide(doc, "iso-8859-1") == text::Encoding::Windows1252);
}

TEST(web_text_decide_reads_a_meta_charset_inside_the_prescan) {
  CHECK(text::decide("<html><head><meta charset=windows-1252>", "") == text::Encoding::Windows1252);
  CHECK(text::decide("<meta http-equiv='Content-Type' "
                     "content='text/html; charset=iso-8859-1'>", "") ==
        text::Encoding::Windows1252);
  // Un http-equiv qui n'est PAS content-type ne décide rien.
  CHECK(text::decide("<meta http-equiv='refresh' content='0; charset=iso-8859-1'>", "") ==
        text::Encoding::Utf8);
}

TEST(web_text_decide_stops_at_the_prescan_boundary) {
  // LA BORNE DU PRÉ-BALAYAGE EST CE QUI REND LE REDÉMARRAGE ATTEIGNABLE : un
  // <meta> au-delà de kSniffBytes n'est PAS vu ici, et c'est HtmlPage qui le
  // rattrapera. Sans cette borne, le redémarrage n'aurait aucun producteur.
  std::string doc(text::kSniffBytes, ' ');
  doc += "<meta charset=windows-1252>";
  CHECK(text::decide(doc, "") == text::Encoding::Utf8);
  std::string juste_avant(text::kSniffBytes - 28, ' ');
  juste_avant += "<meta charset=windows-1252>";
  CHECK(text::decide(juste_avant, "") == text::Encoding::Windows1252);
}

TEST(web_text_decide_defaults_to_utf8_and_that_is_a_declared_deviation) {
  // LA NORME fait dépendre le défaut de la LOCALE (fr -> windows-1252). Ce
  // moteur choisit UTF-8 : un .html local sans déclaration, écrit en 2026, est
  // UTF-8 bien plus souvent, et lire de l'UTF-8 comme du windows-1252 produit
  // du mojibake sur CHAQUE caractère accentué -- dans un projet dont tous les
  // commentaires sont en français accentué, ce mode d'échec se verrait tous
  // les jours. Déviation figée ici pour ne pas être redécouverte comme un
  // défaut de conformité.
  CHECK(text::decide("<p>rien du tout</p>", "") == text::Encoding::Utf8);
  CHECK(text::decide("", "") == text::Encoding::Utf8);
  CHECK(text::decide("<p>x</p>", "invente-1234") == text::Encoding::Utf8);
}
```

```cpp
// tests/test_web_loader.cpp -- ajouts

TEST(web_loader_a_file_with_a_bom_gets_its_charset) {
  TempDir d;
  const std::string p = d.write("bom.html", "\xEF\xBB\xBF<p>salut</p>");
  Loader l;
  Interrupt in;
  (void)l.start(Request{*parse_url("file://" + p)});
  const auto r = l.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->ok);
  CHECK_EQ(r->mime, std::string("text/html"));
  CHECK_EQ(r->charset, std::string("UTF-8"));
  // ⚠️ LE BOM RESTE DANS LE CORPS. C'est le décodeur qui le retire, pas le
  // chargeur : `body` porte les octets du fichier, et HtmlPage les conserve
  // BRUTS pour pouvoir les redécoder si un <meta> tardif contredit.
  CHECK_EQ(r->body.substr(0, 3), std::string("\xEF\xBB\xBF"));
}

TEST(web_loader_a_file_without_a_bom_leaves_the_charset_empty) {
  TempDir d;
  const std::string p = d.write("nu.html", "<p>salut</p>");
  Loader l;
  Interrupt in;
  (void)l.start(Request{*parse_url("file://" + p)});
  const auto r = l.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->charset.empty());   // le chargeur ne DEVINE pas : decide() décidera
}

TEST(web_loader_a_data_url_moves_the_charset_out_of_the_mime) {
  Loader l;
  Interrupt in;
  (void)l.start(Request{*parse_url("data:text/html;charset=iso-8859-1,%3Cp%3E%E9%3C/p%3E")});
  const auto r = l.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->ok);
  CHECK_EQ(r->mime, std::string("text/html"));          // SANS le paramètre
  CHECK_EQ(r->charset, std::string("windows-1252"));    // CANONIQUE, pas l'alias
  CHECK_EQ(r->body, std::string("<p>\xE9</p>"));
}

TEST(web_loader_a_data_url_with_an_unknown_charset_still_serves_its_body) {
  Loader l;
  Interrupt in;
  (void)l.start(Request{*parse_url("data:text/html;charset=shift_jis,abc")});
  const auto r = l.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->ok);                                  // un paramètre inconnu est IGNORÉ,
  CHECK_EQ(r->body, std::string("abc"));         // jamais un refus
  CHECK(r->charset.empty());
  CHECK_EQ(r->mime, std::string("text/html"));   // et il est retiré du mime quand même
}

TEST(web_loader_a_data_url_keeps_a_parameter_that_is_not_charset) {
  Loader l;
  Interrupt in;
  (void)l.start(Request{*parse_url("data:text/html;boundary=xyz,abc")});
  const auto r = l.poll(in);
  REQUIRE(r.has_value());
  CHECK_EQ(r->mime, std::string("text/html;boundary=xyz"));
  CHECK(r->charset.empty());
}
```

```cpp
// tests/test_web_html.cpp -- ajouts

TEST(web_html_tree_builder_reports_only_a_late_meta_charset) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  Interrupt in;
  // Un <meta> DANS le pré-balayage : rien à signaler, decide() l'a déjà lu.
  p.append("<meta charset=windows-1252><p>a</p>");
  p.close();
  CHECK(p.pump(in) == html::ParseStatus::Done);
  CHECK(!p.tree_builder().discovered_encoding().has_value());
}

TEST(web_html_tree_builder_reports_a_meta_charset_beyond_the_prescan) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  Interrupt in;
  std::string bourrage = "<p>";
  bourrage.append(text::kSniffBytes, 'x');
  bourrage += "</p><meta charset=windows-1252><p>a</p>";
  p.append(bourrage);
  p.close();
  CHECK(p.pump(in) == html::ParseStatus::Done);
  const auto e = p.tree_builder().discovered_encoding();
  REQUIRE(e.has_value());
  CHECK(*e == text::Encoding::Windows1252);
}
```

```cpp
// tests/test_web_page.cpp -- ajouts (préfixe web_page_html_)

namespace {
// Une page dont le <meta charset> tombe DERRIÈRE le pré-balayage, avec un
// accent en windows-1252 (0xE9) APRÈS lui : lue en UTF-8, l'octet est mal
// formé et devient U+FFFD ; lue en windows-1252, c'est « é ».
std::string page_tardive() {
  std::string s = "<p>";
  s.append(sshos::web::text::kSniffBytes, 'x');
  s += "</p><meta charset=\"windows-1252\"><p>caf\xE9</p>";
  return s;
}
}  // namespace

TEST(web_page_html_a_late_meta_charset_restarts_the_decoding) {
  HtmlPage page(page_tardive(), /*transport_charset=*/"", *parse_url("file:///p.html"));
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  CHECK_EQ(page.encoding_restarts_for_tests(), size_t{1});
  CHECK(page.text_in_range(0, page.source_size_for_tests()).find("café") != std::string::npos);
}

TEST(web_page_html_a_second_contradictory_meta_charset_is_ignored) {
  // ⚠️ `restarted_` N'EST PAS DE LA PRUDENCE, C'EST UNE BORNE DE TERMINAISON.
  // Deux <meta> contradictoires au-delà du pré-balayage feraient osciller le
  // moteur entre deux encodages INDÉFINIMENT, et Interrupt ne peut pas couper
  // une boucle qui PROGRESSE. Retirer le garde ne rend pas ce cas rouge : il
  // le rend ÉTERNEL, et c'est le superviseur de tests/main.cpp qui le tue
  // (« timeout : le cas n'a pas rendu la main »). Le compteur ci-dessous rend
  // le garde discriminé par une ASSERTION plutôt que par une horloge.
  std::string s = "<p>";
  s.append(sshos::web::text::kSniffBytes, 'x');
  s += "</p><meta charset=\"windows-1252\"><p>caf\xE9</p>";
  s.append(sshos::web::text::kSniffBytes, 'y');
  s += "<meta charset=\"utf-8\"><p>fin</p>";
  HtmlPage page(s, "", *parse_url("file:///p.html"));
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  CHECK_EQ(page.encoding_restarts_for_tests(), size_t{1});   // UN, jamais deux
}

TEST(web_page_html_the_restart_empties_the_tree_before_rebuilding) {
  // L'APPELANT DE PRODUCTION DE clear_children() ET DE remove(). Sans le
  // vidage, le premier passage laisse ses nœuds derrière lui et le document
  // porte DEUX fois le même bourrage.
  HtmlPage page(page_tardive(), "", *parse_url("file:///p.html"));
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  size_t paragraphes = 0;
  const dom::Document& doc = page.document_for_tests();
  for (auto c = doc.first_child(doc.body()); c; c = doc.next_sibling(*c)) {
    if (doc.local_name(*c) == std::string_view("p")) ++paragraphes;
  }
  CHECK_EQ(paragraphes, size_t{2});   // le bourrage et « café », pas quatre
}

TEST(web_page_html_a_page_declared_by_transport_needs_no_restart) {
  HtmlPage page("<p>caf\xE9</p>", "iso-8859-1", *parse_url("file:///p.html"));
  Interrupt in;
  CHECK(page.layout(40, in) == Halt::Done);
  CHECK_EQ(page.encoding_restarts_for_tests(), size_t{0});
  CHECK(page.text_in_range(0, page.source_size_for_tests()).find("café") != std::string::npos);
}
```

- [ ] **Étape 2 : les lancer et constater l'échec**

Lancer :

```bash
cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_text_
```

Attendu : **ÉCHEC de compilation**, `fatal error: web/text/sniff.hpp: Aucun fichier ou dossier
de ce type`, puis, une fois `sniff.hpp` vide créé, `error: 'windows1252_high' is not a member of
'sshos::web::text'`. Ensuite, à l'exécution :

```
  FAIL tests/test_web_text.cpp:NN  CHECK(*e == text::Encoding::Windows1252)
```

⚠️ **Et c'est tout ce que la ligne dira.** `CHECK(a == b)` n'imprime pas les deux valeurs, là où
`CHECK_EQ` les imprimerait — c'est le prix de la règle d'assertion du jalon (« Décisions
transverses », point 1), payé ici et partout ailleurs, et il est délibéré : le nom de
l'énumérateur attendu **est dans la ligne**, et il n'y a que deux valeurs possibles.

pour `web_text_the_four_legacy_labels_are_windows_1252` — la table de la tâche 2 ne connaît que
les six étiquettes d'UTF-8.

```bash
./build-release/termos_tests web_loader_a_data_url_moves
./build-release/termos_tests web_page_html_
```

Attendu : `obtenu = "text/html;charset=iso-8859-1"` / `attendu = "text/html"`, et pour
`web_page_html_a_late_meta_charset_restarts_the_decoding`, `encoding_restarts_for_tests()`
n'existe pas encore (échec de compilation), puis `obtenu = 0 / attendu = 1`.

- [ ] **Étape 3 : l'implémentation minimale**

**3a — `src/web/text/encoding.hpp` : les 32 positions hautes**

```cpp
// L'IMAGE DES 32 POSITIONS HAUTES DE windows-1252 (0x80..0x9F).
// ⚠️ PUBLIQUE PARCE QU'ELLE A DEUX APPELANTS RÉELS, PAS PAR COMMODITÉ :
// Decoder::decode() ci-dessous, et l'état NumericCharacterReferenceEnd du
// tokeniseur (tâche 5), dont la norme HTML exige exactement ce remplacement
// pour les références numériques de la plage C1 (`&#128;` -> U+20AC). Deux
// tables écrites séparément auraient divergé au premier correctif, et rien
// ne l'aurait signalé.
// ⚠️ Hors de 0x80..0x9F elle rend `byte` : la page de code est l'identité
// partout ailleurs (ASCII en bas, Latin-1 en haut).
[[nodiscard]] char32_t windows1252_high(uint8_t byte);
```

```cpp
// src/web/text/encoding.cpp
namespace {

// ⚠️ `inline constexpr`, JAMAIS une std::map construite au chargement :
// CMakeLists.txt:17 globe src/**/*.cpp en RÉCURSIF dans sshos_core, donc tout
// constructeur global non trivial écrit sous src/web/ s'exécute DANS LE DÉMON,
// à chaque démarrage du bureau, y compris quand aucun navigateur n'est ouvert.
// Vérifiable : nm libsshos_core.a | grep _GLOBAL__sub_I_ | grep web
inline constexpr char32_t kHigh[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

struct Label { std::string_view name; Encoding enc; };

// LES ÉTIQUETTES DE LA NORME ENCODING POUR LES DEUX SEULS ENCODAGES DE CE
// MOTEUR. Triées : la recherche est linéaire sur 23 entrées, ce qui est plus
// rapide qu'une dichotomie et se lit mieux ; c'est la TABLE DES ENTITÉS
// (2 231 entrées, tâche 5) qui exige une dichotomie, pas celle-ci.
inline constexpr Label kLabels[] = {
    {"ansi_x3.4-1968", Encoding::Windows1252}, {"ascii", Encoding::Windows1252},
    {"cp1252", Encoding::Windows1252},         {"cp819", Encoding::Windows1252},
    {"csisolatin1", Encoding::Windows1252},    {"ibm819", Encoding::Windows1252},
    {"iso-8859-1", Encoding::Windows1252},     {"iso-ir-100", Encoding::Windows1252},
    {"iso8859-1", Encoding::Windows1252},      {"iso88591", Encoding::Windows1252},
    {"iso_8859-1", Encoding::Windows1252},     {"iso_8859-1:1987", Encoding::Windows1252},
    {"l1", Encoding::Windows1252},             {"latin1", Encoding::Windows1252},
    {"us-ascii", Encoding::Windows1252},       {"windows-1252", Encoding::Windows1252},
    {"x-cp1252", Encoding::Windows1252},
    {"unicode-1-1-utf-8", Encoding::Utf8},     {"unicode11utf8", Encoding::Utf8},
    {"unicode20utf8", Encoding::Utf8},         {"utf-8", Encoding::Utf8},
    {"utf8", Encoding::Utf8},                  {"x-unicode20utf8", Encoding::Utf8},
};

[[nodiscard]] bool ascii_ws(char c) {
  return c == 0x09 || c == 0x0A || c == 0x0C || c == 0x0D || c == 0x20;
}

}  // namespace

char32_t windows1252_high(uint8_t byte) {
  if (byte < 0x80 || byte > 0x9F) return static_cast<char32_t>(byte);
  return kHigh[byte - 0x80];
}

std::optional<Encoding> encoding_from_label(std::string_view label) {
  while (!label.empty() && ascii_ws(label.front())) label.remove_prefix(1);
  while (!label.empty() && ascii_ws(label.back())) label.remove_suffix(1);
  if (label.empty()) return std::nullopt;
  std::string bas;
  bas.reserve(label.size());
  for (const char c : label) {
    bas += (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
  }
  for (const Label& l : kLabels) {
    if (l.name == bas) return l.enc;
  }
  return std::nullopt;
}

std::string_view label_of(Encoding e) {
  return e == Encoding::Utf8 ? "UTF-8" : "windows-1252";
}
```

**3b — `src/web/text/decoder.hpp` / `.cpp` : windows-1252, le BOM, la séquence gardée**

```cpp
// src/web/text/decoder.hpp -- la partie privée qui change
 private:
  Encoding enc_;
  // LA SÉQUENCE INCOMPLÈTE DE FIN DE TRANCHE, GARDÉE. C'est toute la raison
  // d'être de cette classe : HtmlPage alimente l'analyseur par tranches de
  // kFeedSlice octets (§7.6) et une séquence de trois octets tombe à cheval
  // dès la première page accentuée.
  std::string pending_;
  // LE BOM SE RETIRE UNE FOIS, ET SEULEMENT EN TÊTE. Un U+FEFF plus loin dans
  // le document est un caractère ordinaire, et le retirer serait une perte de
  // contenu -- exactement ce que le mode lecture s'interdit.
  bool at_start_ = true;
```

```cpp
// src/web/text/decoder.cpp
namespace {
constexpr std::string_view kReplacement = "\xEF\xBF\xBD";   // U+FFFD

void append_utf8(std::string& out, char32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}
}  // namespace

Decoder::Decoder(Encoding e) : enc_(e) {}
Encoding Decoder::encoding() const { return enc_; }

std::string Decoder::decode(std::string_view bytes) {
  std::string out;
  if (enc_ == Encoding::Windows1252) {
    // ⚠️ WINDOWS-1252 NE PEUT PAS ÉCHOUER : les 256 octets ont une image, et
    // il n'y a donc ni séquence incomplète à garder, ni U+FFFD à produire.
    // Un décodeur symétrique du décodeur UTF-8 « par prudence » aurait ajouté
    // deux chemins qu'aucun octet ne peut atteindre.
    out.reserve(bytes.size() * 2);
    for (const char b : bytes) append_utf8(out, windows1252_high(static_cast<uint8_t>(b)));
    at_start_ = false;
    return out;
  }

  std::string in;
  if (pending_.empty()) {
    in.assign(bytes);
  } else {
    in = pending_;
    in.append(bytes);
  }
  pending_.clear();
  out.reserve(in.size());

  size_t i = 0;
  while (i < in.size()) {
    const auto b0 = static_cast<unsigned char>(in[i]);
    size_t need = 0;
    char32_t cp = 0, mini = 0;
    if (b0 < 0x80) {
      need = 0; cp = b0; mini = 0x00;
    } else if (b0 >= 0xC2 && b0 <= 0xDF) {
      need = 1; cp = b0 & 0x1Fu; mini = 0x80;
    } else if (b0 >= 0xE0 && b0 <= 0xEF) {
      need = 2; cp = b0 & 0x0Fu; mini = 0x800;
    } else if (b0 >= 0xF0 && b0 <= 0xF4) {
      need = 3; cp = b0 & 0x07u; mini = 0x10000;
    } else {
      // C0/C1 nus, 0xC0/0xC1 (surlong), 0xF5..0xFF : MAL FORMÉ, jamais un
      // refus -- une page à demi lisible bat une page absente.
      out.append(kReplacement); ++i; at_start_ = false; continue;
    }
    if (i + need + 1 > in.size()) {
      pending_.assign(in, i, in.size() - i);   // GARDÉE pour le prochain appel
      break;
    }
    bool mauvais = false;
    for (size_t k = 1; k <= need; ++k) {
      const auto bk = static_cast<unsigned char>(in[i + k]);
      if (bk < 0x80 || bk > 0xBF) { mauvais = true; break; }
      cp = (cp << 6) | (bk & 0x3Fu);
    }
    if (mauvais || cp < mini || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
      out.append(kReplacement); ++i; at_start_ = false; continue;
    }
    i += need + 1;
    if (at_start_) {
      at_start_ = false;
      if (cp == 0xFEFF) continue;   // LE BOM, RETIRÉ UNE FOIS -- et une seule
    }
    append_utf8(out, cp);
  }
  return out;
}

std::string Decoder::finish() {
  // VIDE LA SÉQUENCE INCOMPLÈTE RESTANTE EN U+FFFD, UN SEUL.
  // ⚠️ DÉVIATION DÉCLARÉE : la norme produit parfois PLUSIEURS U+FFFD pour une
  // même séquence tronquée (un par octet non ré-analysable). Ce décodeur en
  // produit UN. Rien au J2 ne distingue les deux -- ni le mode lecture, ni
  // text_in_range() -- et écrire la règle fine sans un cas qui la sépare
  // serait du code que rien ne tient.
  // APPELANT DE PRODUCTION : HtmlPage::layout(), juste avant
  // HtmlParser::close() (§7.6).
  std::string out;
  if (!pending_.empty()) { out.append(kReplacement); pending_.clear(); }
  at_start_ = false;
  return out;
}
```

**3c — `src/web/text/sniff.hpp` / `.cpp`**

```cpp
// src/web/text/sniff.hpp
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string_view>

#include "web/text/encoding.hpp"

namespace sshos::web::text {

// LE PRÉ-BALAYAGE, BORNÉ. 1024 octets : la valeur de la norme, et elle borne
// aussi le coût du REDÉMARRAGE d'encodage -- au-delà, un <meta charset> tardif
// coûte une reconstruction complète de l'arbre, ce qui est le prix juste pour
// une page qui ment sur son propre encodage.
inline constexpr size_t kSniffBytes = 1024;

// LE BOM SEUL, SANS REGARDER LE BALISAGE. C'est ce que web/loader appelle.
// ⚠️ FF FE et FE FF rendent nullopt : les deux UTF-16 appartiennent au
// SATELLITE d'encodages hérités (J5a, décision 3). Rendre « UTF-8 » par repli
// serait un mensonge silencieux ; nullopt laisse le défaut s'appliquer et la
// page être visiblement illisible.
[[nodiscard]] std::optional<Encoding> bom(std::string_view head);

// L'ÉTIQUETTE PORTÉE PAR UN <meta>, VUE À TRAVERS UN ACCESSEUR D'ATTRIBUT qui
// rend la valeur d'un nom, ou une vue VIDE si l'attribut est absent.
// ⚠️ CET ACCESSEUR N'EST PAS UNE COQUETTERIE : le second appelant est
// TreeBuilder::accept() (§6, le <meta> tardif), qui tient des html::Attribute,
// et l'arête web/text -> web/html est INTERDITE (§4.3, couches.py). Sans lui,
// la règle « charset, sinon http-equiv=content-type + content » serait écrite
// dans deux modules et divergerait au premier correctif.
[[nodiscard]] std::optional<Encoding> encoding_of_meta(
    const std::function<std::string_view(std::string_view)>& attr);

// Ordre de décision, et il est celui de la norme :
//   1. BOM  ->  gagne toujours, MÊME contre un <meta charset> contraire
//   2. l'étiquette du transport (`resp.charset` : paramètre data:, ou le BOM)
//   3. <meta charset=…> ou <meta http-equiv content-type> dans les kSniffBytes
//   4. le défaut, UTF-8 -- DÉVIATION DÉCLARÉE (la norme dit « selon la
//      locale », donc windows-1252 en fr ; voir le cas
//      web_text_decide_defaults_to_utf8_and_that_is_a_declared_deviation)
[[nodiscard]] Encoding decide(std::string_view head, std::string_view transport_label);

}  // namespace sshos::web::text
```

```cpp
// src/web/text/sniff.cpp
namespace {

[[nodiscard]] bool ws_or_slash(char c) {
  return c == 0x09 || c == 0x0A || c == 0x0C || c == 0x0D || c == 0x20 || c == '/';
}

[[nodiscard]] char bas(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; }

[[nodiscard]] bool ci_equals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (bas(a[i]) != bas(b[i])) return false;
  }
  return true;
}

[[nodiscard]] bool ci_prefix(std::string_view s, std::string_view p) {
  return s.size() >= p.size() && ci_equals(s.substr(0, p.size()), p);
}

// LE PARAMÈTRE `charset=` D'UNE VALEUR DE content-type. Guillemets simples ou
// doubles acceptés ; sans guillemets, la valeur s'arrête au premier `;` ou
// blanc. C'est ce que la norme appelle « extracting an encoding from a meta
// element », réduit à ce que le J2 peut atteindre.
[[nodiscard]] std::string_view charset_param(std::string_view v) {
  for (size_t i = 0; i + 8 <= v.size(); ++i) {
    if (!ci_prefix(v.substr(i), "charset")) continue;
    size_t j = i + 7;
    while (j < v.size() && (v[j] == ' ' || v[j] == '\t')) ++j;
    if (j >= v.size() || v[j] != '=') continue;
    ++j;
    while (j < v.size() && (v[j] == ' ' || v[j] == '\t')) ++j;
    if (j < v.size() && (v[j] == '"' || v[j] == '\'')) {
      const char q = v[j++];
      const size_t fin = v.find(q, j);
      return fin == std::string_view::npos ? std::string_view() : v.substr(j, fin - j);
    }
    size_t fin = j;
    while (fin < v.size() && v[fin] != ';' && v[fin] != ' ' && v[fin] != '\t') ++fin;
    return v.substr(j, fin - j);
  }
  return {};
}

// Lit un attribut à partir de `i` (qui pointe dans le contenu de la balise) et
// avance `i`. Rend faux quand il n'y a plus d'attribut avant le `>`.
[[nodiscard]] bool read_attribute(std::string_view s, size_t& i,
                                  std::string& name, std::string& value) {
  while (i < s.size() && ws_or_slash(s[i])) ++i;
  if (i >= s.size() || s[i] == '>') return false;
  name.clear();
  value.clear();
  while (i < s.size() && !ws_or_slash(s[i]) && s[i] != '=' && s[i] != '>') name += bas(s[i++]);
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
  if (i >= s.size() || s[i] != '=') return !name.empty();
  ++i;
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
  if (i < s.size() && (s[i] == '"' || s[i] == '\'')) {
    const char q = s[i++];
    while (i < s.size() && s[i] != q) value += s[i++];
    if (i < s.size()) ++i;
    return true;
  }
  while (i < s.size() && !ws_or_slash(s[i]) && s[i] != '>') value += s[i++];
  return true;
}

}  // namespace

std::optional<Encoding> bom(std::string_view head) {
  if (head.size() >= 3 && static_cast<unsigned char>(head[0]) == 0xEF &&
      static_cast<unsigned char>(head[1]) == 0xBB &&
      static_cast<unsigned char>(head[2]) == 0xBF) {
    return Encoding::Utf8;
  }
  return std::nullopt;
}

std::optional<Encoding> encoding_of_meta(
    const std::function<std::string_view(std::string_view)>& attr) {
  if (const std::string_view cs = attr("charset"); !cs.empty()) {
    return encoding_from_label(cs);
  }
  if (const std::string_view he = attr("http-equiv");
      ci_equals(he, "content-type") || ci_equals(he, "Content-Type")) {
    if (const std::string_view v = charset_param(attr("content")); !v.empty()) {
      return encoding_from_label(v);
    }
  }
  return std::nullopt;
}

Encoding decide(std::string_view head, std::string_view transport_label) {
  if (const auto b = bom(head)) return *b;                            // 1
  if (const auto t = encoding_from_label(transport_label)) return *t;  // 2
  const std::string_view zone = head.substr(0, std::min(head.size(), kSniffBytes));
  for (size_t i = 0; i + 5 < zone.size(); ++i) {
    if (zone[i] != '<' || !ci_prefix(zone.substr(i + 1), "meta") || !ws_or_slash(zone[i + 5])) {
      continue;
    }
    size_t j = i + 5;
    std::string name, value, charset, http_equiv, content;
    while (read_attribute(zone, j, name, value)) {
      if (name == "charset") charset = value;
      else if (name == "http-equiv") http_equiv = value;
      else if (name == "content") content = value;
    }
    const auto e = encoding_of_meta([&](std::string_view n) -> std::string_view {
      if (n == "charset") return charset;
      if (n == "http-equiv") return http_equiv;
      if (n == "content") return content;
      return {};
    });
    if (e) return *e;                                                  // 3
  }
  return Encoding::Utf8;                                               // 4
}
```

**3d — `src/web/loader/loader.cpp` : l'écrivain de `Response::charset`**

À la fin de `load_file()` (`loader.cpp:228-230`), **avant** le `std::move(body)` :

```cpp
  resp.ok = true;
  resp.mime = guess_mime_from_extension(path);
  // L'ÉCRIVAIN DE `Response::charset`, ET IL NE LIT QUE LE BOM (§5.2). Le
  // chargeur n'analyse pas de HTML : y chercher un <meta charset> créerait
  // l'arête web/loader -> web/html, qui n'a AUCUNE raison d'exister. Le <meta>
  // est reniflé plus haut, dans HtmlPage, par text::decide().
  // ⚠️ LU AVANT LE std::move CI-DESSOUS, évidemment -- et c'est le genre de
  // ligne qu'un correctif ultérieur déplace sans y penser.
  if (const auto e = text::bom(std::string_view(body).substr(0, std::min<size_t>(body.size(), 3)))) {
    resp.charset = std::string(text::label_of(*e));
  }
  resp.body = std::move(body);
```

Dans `load_data_url()`, entre le retrait de `;base64` et `resp.mime = …` (`loader.cpp:255-264`) :

```cpp
  // LE PARAMÈTRE `;charset=`, RETIRÉ DE `mime` ET DÉPOSÉ DANS `charset` (§5.2).
  // ⚠️ UN PARAMÈTRE INCONNU EST IGNORÉ, PAS REFUSÉ : le corps reste servi. Une
  // page à demi lisible bat une page absente, et `shift_jis` (satellite J5a)
  // est le cas normal, pas l'attaque.
  // ⚠️ ET IL SORT DU MIME DANS LES DEUX CAS, connu ou non : make_page() compare
  // le type de média SANS SES PARAMÈTRES, et laisser un `charset` inconnu
  // derrière lui ferait dépendre le branchement d'une étiquette qu'on vient
  // justement de déclarer inconnue.
  for (size_t p = header.find(';'); p != std::string::npos; p = header.find(';', p + 1)) {
    const size_t eq = header.find('=', p + 1);
    if (eq == std::string::npos) break;
    std::string_view cle(header.data() + p + 1, eq - p - 1);
    while (!cle.empty() && (cle.front() == ' ' || cle.front() == '\t')) cle.remove_prefix(1);
    while (!cle.empty() && (cle.back() == ' ' || cle.back() == '\t')) cle.remove_suffix(1);
    if (!ci_equals(cle, "charset")) continue;
    size_t fin = header.find(';', eq + 1);
    if (fin == std::string::npos) fin = header.size();
    const std::string valeur = header.substr(eq + 1, fin - eq - 1);
    if (const auto enc = text::encoding_from_label(valeur)) {
      resp.charset = std::string(text::label_of(*enc));   // CANONIQUE, pas l'alias
    }
    header.erase(p, fin - p);
    break;
  }
  resp.mime = header.empty() ? "text/plain" : header;
```

`loader.cpp` gagne `#include "web/text/sniff.hpp"` — l'arête `web/loader → web/text` est
**autorisée** (§4.2) et `couches.py --strict` doit rester muet après l'ajout.

**3e — `src/web/html/tree_builder.hpp` / `.cpp` : `discovered_encoding()`**

```cpp
// src/web/html/tree_builder.hpp -- ajouts
 public:
  // <meta charset> DÉCOUVERT AU-DELÀ DU PRÉ-BALAYAGE de kSniffBytes (§6).
  // ⚠️ AU-DELÀ SEULEMENT, ET C'EST LA MOITIÉ DU CONTRAT : dans les kSniffBytes,
  // text::decide() l'a DÉJÀ lu et le décodeur est déjà le bon ; le signaler
  // ferait redémarrer le moteur pour arriver au même encodage -- une
  // reconstruction complète de l'arbre, pour rien, sur chaque page ordinaire,
  // qui porte justement son <meta> en tête.
  // ⚠️ ET LE PREMIER GAGNE : deux <meta> tardifs contradictoires ne font pas
  // osciller cette valeur. La borne de terminaison vit tout de même chez
  // l'appelant (`HtmlPage::restarted_`), parce que c'est LUI qui boucle.
  [[nodiscard]] std::optional<text::Encoding> discovered_encoding() const {
    return discovered_;
  }

 private:
  std::optional<text::Encoding> discovered_;
```

```cpp
// src/web/html/tree_builder.cpp -- dans le traitement d'un StartTagToken,
// AVANT l'insertion (un <meta> qui dépasse kMaxNodes doit tout de même être lu)
  if (t.name == "meta" && t.offset >= text::kSniffBytes && !discovered_) {
    discovered_ = text::encoding_of_meta([&t](std::string_view n) -> std::string_view {
      for (const Attribute& a : t.attrs) {
        if (a.name == n) return a.value;
      }
      return {};
    });
  }
```

**3f — `src/web/engine/html_page.hpp` / `.cpp` : le redémarrage**

```cpp
// src/web/engine/html_page.hpp -- la partie privée qui change
 private:
  // ⚠️ L'ORDRE DE DÉCLARATION EST CHARGE-PORTANT, ET IL EST CELUI DE LA LISTE
  // D'INITIALISATION : `dec_` lit `src_`, `doc_` reçoit la base, `mut_` tient
  // une référence sur `doc_`, `parser_` une sur `mut_`. L'inverser compile et
  // lit un membre non construit.
  std::string src_;                       // LES OCTETS BRUTS, CONSERVÉS : sans
                                          // eux, aucun redémarrage n'est possible
  std::string transport_charset_;
  size_t fed_ = 0;
  text::Decoder dec_;
  dom::Document doc_;
  dom::Mutation mut_{doc_};
  // ⚠️ std::optional, ET C'EST LE REDÉMARRAGE QUI L'EXIGE. HtmlParser tient un
  // jeton partiel, une pile d'éléments ouverts et un tampon dont les décalages
  // viennent d'un AUTRE décodage : les trois se jettent ENSEMBLE ou pas du
  // tout. Il n'est ni copiable ni assignable (il porte une Mutation& et un
  // InputStream), donc emplace() est le seul verbe qui existe.
  std::optional<html::HtmlParser> parser_;
  paint::ReadingModeBuilder builder_;
  paint::DisplayList list_;
  bool parse_done_ = false;
  // ⚠️ BORNE DE TERMINAISON, PAS PRUDENCE. Voir maybe_restart_encoding().
  bool restarted_ = false;
  size_t encoding_restarts_ = 0;

  void maybe_restart_encoding();
  void restart_with(text::Encoding e);

 public:
  // Frère de PlainTextPage::layout_count_for_tests() (page.hpp:135) : il rend
  // le garde `restarted_` discriminé par une ASSERTION plutôt que par le
  // superviseur de délai de tests/main.cpp.
  [[nodiscard]] size_t encoding_restarts_for_tests() const { return encoding_restarts_; }

  // LA TAILLE DES OCTETS BRUTS. Suffixée `_for_tests` par la convention du
  // dépôt : son seul lecteur est le cas qui borne un text_in_range() sur tout
  // le document, et un `source_size()` nu échapperait aux DEUX passages de
  // balayage.py. ⚠️ C'est la taille des octets BRUTS, pas du flux décodé : sur
  // une page windows-1252 les deux diffèrent, et comme borne SUPÉRIEURE d'une
  // plage la première convient (elle majore toujours la seconde).
  [[nodiscard]] size_t source_size_for_tests() const { return src_.size(); }
```

```cpp
// src/web/engine/html_page.cpp
HtmlPage::HtmlPage(std::string source, std::string_view charset_label, Url base)
    : src_(std::move(source)),
      transport_charset_(charset_label),
      // LE POINT OÙ decide() ENTRE EN PRODUCTION. `head` est BORNÉ à
      // kSniffBytes : au-delà, c'est le <meta> tardif et le redémarrage.
      dec_(text::decide(std::string_view(src_).substr(0, std::min(src_.size(), text::kSniffBytes)),
                        transport_charset_)),
      // ⚠️ LA BASE PASSE PAR LE CONSTRUCTEUR DE `Document`, ET IL N'Y A PAS
      // D'AUTRE PORTE. Une première rédaction appelait ici un
      // `doc_.set_base_url_at_construction(base)` : cette méthode n'existe pas,
      // aucune tâche ne la produit, et surtout elle CASSERAIT la promesse
      // absolue du §8.2 (« AUCUNE MÉTHODE PUBLIQUE NON-const, SANS AUCUNE
      // EXCEPTION »), qui s'est déjà cassée une fois sur le papier. La tâche 2
      // fournit `explicit Document(Url base)` exactement pour ça : un
      // constructeur n'est pas une méthode non-const, l'invariant porte sur ce
      // qui peut écrire APRÈS construction.
      doc_(std::move(base)),
      parser_(std::in_place, mut_, doc_.root()) {}

void HtmlPage::maybe_restart_encoding() {
  // ⚠️ `restarted_` N'EST PAS DE LA PRUDENCE, C'EST UNE BORNE DE TERMINAISON.
  // Une page qui porte DEUX <meta charset> contradictoires au-delà du
  // pré-balayage ferait osciller le moteur entre deux encodages
  // INDÉFINIMENT, et Interrupt ne peut pas couper une boucle qui PROGRESSE :
  // chaque tour consomme, chaque tour recommence. Le second redémarrage est
  // IGNORÉ. Cas : web_page_html_a_second_contradictory_meta_charset_is_ignored
  if (restarted_) return;
  const auto e = parser_->tree_builder().discovered_encoding();
  if (!e || *e == dec_.encoding()) return;
  restarted_ = true;
  ++encoding_restarts_;
  mut_.clear_children(doc_.root());   // -> Mutation::remove(), en boucle
  restart_with(*e);
}

void HtmlPage::restart_with(text::Encoding e) {
  dec_ = text::Decoder(e);
  fed_ = 0;                            // les octets BRUTS de src_ sont redécodés
  parse_done_ = false;
  parser_.emplace(mut_, doc_.root());  // analyseur NEUF : voir l'en-tête
  list_ = paint::DisplayList{};        // aucun bloc ne survit à un arbre vidé
}
```

Et la boucle de `layout()` (§7.6) conserve, **en fin de corps de boucle**, l'appel qui donne à
ces deux méthodes leur appelant de production — les `parser_.` deviennent `parser_->` :

```cpp
    maybe_restart_encoding();               // §6, une seule fois par document
```

**3g — `src/web/engine/make_page.cpp` : LA LIGNE.** La tâche 2 l'annonçait ; c'est ici qu'elle
s'écrit, et **ce changement d'une ligne EST la preuve de l'appelant** de tout `web/text` :

```cpp
  if (type_nu(resp.mime) == "text/html") {
    // ⚠️ `resp.charset` AVAIT UN ÉCRIVAIN DEPUIS LE J1 (le champ existait,
    // loader.hpp:31) ET AUCUN, NI ÉCRIVAIN NI LECTEUR, DANS TOUT LE DÉPÔT.
    // Cette tâche lui donne les deux : le Loader l'écrit (3d), et cette ligne
    // le lit. Sans elle, `decide()`, `encoding_from_label()`, `label_of()`,
    // `windows1252_high()` et la branche windows-1252 du décodeur n'auraient
    // pour tout appelant que des cas -- exactement l'état que
    // tools/atteignabilite.py existe pour signaler.
    return std::make_unique<HtmlPage>(resp.body, resp.charset, base);
  }
```

Et le cas qui le discrimine, dans `tests/test_web_engine.cpp`, à côté de ceux de la tâche 2 :

```cpp
TEST(web_engine_make_page_hands_the_transport_charset_to_the_page) {
  // ⚠️ SANS LA LIGNE CI-DESSUS, CE CAS EST LE SEUL QUI TOMBE, et il tombe sur
  // du mojibake plutôt que sur une valeur de retour : `data:` porte son
  // charset dans le paramètre que load_data_url() vient de déplacer, et une
  // page latin-1 lue en UTF-8 rend U+FFFD sur CHAQUE accent.
  Response r;
  r.id = 3;
  r.ok = true;
  r.mime = "text/html";
  r.charset = "windows-1252";
  r.body = "<p>caf\xE9</p>";
  std::unique_ptr<Page> p = make_page(r, Url{});
  REQUIRE(p != nullptr);
  CHECK_EQ(premiere_rangee(*p, 40), std::string("café"));

  // ET L'ÉTIQUETTE VIDE RETOMBE SUR LE DÉFAUT DÉCLARÉ, UTF-8 (§6).
  r.charset.clear();
  r.body = "<p>caf\xC3\xA9</p>";
  std::unique_ptr<Page> q = make_page(r, Url{});
  REQUIRE(q != nullptr);
  CHECK_EQ(premiere_rangee(*q, 40), std::string("café"));
}
```

- [ ] **Étape 4 : les relancer et constater le succès**

```bash
cmake --build build-release -j"$(nproc)" \
  && ./build-release/termos_tests web_text_ \
  && ./build-release/termos_tests web_loader_ \
  && ./build-release/termos_tests web_page_ \
  && ./build-release/termos_tests web_html_
cmake --build build-debug -j"$(nproc)" && ./build-debug/termos_tests web_
python3 tools/couches.py --strict          # l'arête web/loader -> web/text est AUTORISÉE
python3 tools/couches.py --essai           # doit sortir NON NUL et nommer l'arête fabriquée
nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep web   # doit être VIDE
```

⚠️ **Les cinq gardes de cette tâche, et comment chacune est discriminée** — à vérifier en
**retirant réellement la garde**, dix à vingt fois chacune, jamais une seule fois :

| Garde | Le cas qui tombe si on la retire |
|---|---|
| `restarted_` dans `maybe_restart_encoding()` | `web_page_html_a_second_contradictory_meta_charset_is_ignored` : `encoding_restarts_for_tests()` vaut 2, puis 3, puis le superviseur de délai tue le cas |
| `t.offset >= text::kSniffBytes` dans `TreeBuilder` | `web_html_tree_builder_reports_only_a_late_meta_charset` : `discovered_encoding()` a une valeur, et `web_page_html_a_page_declared_by_transport_needs_no_restart` compte un redémarrage inutile |
| `*e == dec_.encoding()` dans `maybe_restart_encoding()` | `web_page_html_a_page_declared_by_transport_needs_no_restart`, si l'on ajoute au document un `<meta charset=iso-8859-1>` tardif **d'accord** avec le transport : sans ce test d'égalité, le moteur redémarre pour arriver au même encodage |
| `if (at_start_)` dans `Decoder::decode()` | `web_text_a_leading_bom_is_stripped_once_and_only_once` : le second U+FEFF disparaît aussi |
| `header.erase(p, fin - p)` dans `load_data_url()` | `web_loader_a_data_url_moves_the_charset_out_of_the_mime` : `mime` reste `text/html;charset=iso-8859-1` |
| `resp.charset` retiré de l'appel de `make_page()` (3g) | `web_engine_make_page_hands_the_transport_charset_to_the_page` : « café » sort en « caf<U+FFFD> ». ⚠️ **C'est LA discrimination de la tâche** : sans elle, tout `web/text` n'aurait pour appelants que des cas |

⚠️ **Et une divergence avec la spec, déclarée plutôt que maquillée.** Le §8.4 attribue au
redémarrage d'encodage un appelant de production pour `TreeBuilder::revalidate_open_elements()`.
**Il n'y en a pas ici** : `restart_with()` construit un analyseur **neuf**, dont la pile
d'éléments ouverts est vide — il n'y a rien à revalider, et appeler la méthode pour la forme
serait un appelant **fabriqué**, exactement le genre de faux positif que
`tools/atteignabilite.py` (tâche 0) existe pour ne pas croire. Son appelant de production au J2
reste `HtmlParser::resume_after_script()` (§7.5), **seul**, et il est exercé par la tâche 9. Le
compte de l'inventaire des treize (tâche 12) doit le refléter : l'entrée n° 8 passe de « deux
appelants, une branche éteinte » à « **un** appelant, une branche éteinte ».

⚠️ **ET CETTE TÂCHE N'ÉCRIT DONC PAS LA MÉTHODE — C'EST LA TÂCHE 6 QUI LA PRODUIT.** La tâche 2
la renvoyait ici, cette tâche la refuse avec l'argument ci-dessus, et la tâche 9 l'appelle :
sans producteur nommé, le cercle se refermait et `resume_after_script()` ne compilait pas. Elle
vit à la tâche 6, avec le reste de `TreeBuilder`, c'est-à-dire **avant** son unique appelant.

- [ ] **Étape 5 : campagne de mutation, puis commiter**

```bash
cp tools/mutation.py /var/tmp/camp_t3.py
# FILES = ["src/web/text/decoder.cpp", "src/web/text/sniff.cpp",
#          "src/web/text/encoding.cpp", "src/web/engine/html_page.cpp"]
# FILTERS = ["web_text_", "web_loader_", "web_page_html_", "web_html_tree_builder_"]
DRY=1 python3 /var/tmp/camp_t3.py
python3 -u /var/tmp/camp_t3.py > /var/tmp/camp_t3.log
```

⚠️ **Restaurer un fichier muté avec `copyfile` + `os.utime` explicite, jamais `shutil.copy2`** :
il préserve la mtime, `make` relie sans recompiler et garde le mutant en silence.

```bash
git add src/web/text/encoding.hpp src/web/text/encoding.cpp \
        src/web/text/decoder.hpp src/web/text/decoder.cpp \
        src/web/text/sniff.hpp src/web/text/sniff.cpp \
        src/web/loader/loader.cpp \
        src/web/html/tree_builder.hpp src/web/html/tree_builder.cpp \
        src/web/html/parser.hpp \
        src/web/engine/html_page.hpp src/web/engine/html_page.cpp \
        src/web/engine/make_page.cpp \
        tests/test_web_text.cpp tests/test_web_loader.cpp \
        tests/test_web_html.cpp tests/test_web_page.cpp tests/test_web_engine.cpp \
  && git commit -m "feat(web/text): windows-1252, le bom, decide() et le redemarrage d'encodage"
```

---

## Tâche 4 : `InputStream` complet, et les trois oracles écrits AVANT le tokeniseur

**Pourquoi les oracles ici et pas à la tâche 5.** La spec est formelle (§16.1, §17) : **O1, O2 et
O3 s'écrivent AVANT le reste du tokeniseur.** Un harnais écrit après le code qu'il doit juger
est un harnais qui décrit ce que le code fait, pas ce qu'il doit faire — et ce projet a déjà
payé sept auditeurs dont la critique finale était sourcée et fausse. Écrits ici, contre le
tokeniseur **réduit** de la tâche 2, les trois oracles ne trouvent rien : c'est normal, et c'est
la preuve qu'ils tournent. Ils deviennent le filet dans lequel la tâche 5 fera atterrir
soixante-treize états neufs.

**Ce que la tâche livre en propre** : le point d'insertion **en pile**, la compaction à **trois**
rebasages, le quota, et `HtmlParser::document_write()`.

**Fichiers :**
- Créer : `src/web/dom/write_outcome.hpp` — l'en-tête **feuille** du §4.2. ⚠️ **Aucune autre
  tâche ne le crée**, et c'est ici qu'il naît parce que c'est ici qu'il gagne son premier
  consommateur (`InputStream::write_at_insertion_point()`). Il vit sous `web/dom` et **surtout
  pas** sous `web/html` : `DomHost::WriteHook` le nommera dans sa signature à la tâche 10, et
  `web/dom → web/html` est l'arête que `couches.py` interdit — « l'arête serait créée par la
  ligne même qui prétend l'éviter » (§19, neuvième correction).
- Modifier : `src/web/html/input_stream.hpp`, `src/web/html/input_stream.cpp`
- Modifier : `src/web/html/parser.hpp`, `src/web/html/parser.cpp`
- Créer : `tests/html_oracles.hpp`
- Créer : `tests/test_web_html_oracles.cpp`
- Test : `tests/test_web_html.cpp` (les cas unitaires d'`InputStream`)

> ⚠️ `tests/html_oracles.hpp` est un **en-tête**, pas un `test_*.cpp` : le glob de
> `CMakeLists.txt:26` ne prend que `tests/test_*.cpp`, et `target_include_directories(termos_tests
> PRIVATE tests)` (`CMakeLists.txt:28`) rend `#include "html_oracles.hpp"` disponible. C'est le
> précédent de `tests/harness.hpp` et `tests/fake_apps.hpp`. **Ne pas le nommer
> `test_html_oracles.hpp`** : il serait toujours ignoré par le glob, mais un lecteur croirait
> l'inverse.

**Interfaces :**

- **Consomme** (tâche 2, sauf mention) :

```cpp
// src/web/html/input_stream.hpp                   -- tâche 2, forme réduite
class InputStream {
 public:
  void append(std::string_view utf8);
  void close();
  [[nodiscard]] bool closed() const;
  [[nodiscard]] int next();
  [[nodiscard]] int peek(size_t k = 0) const;
  void unconsume(size_t n = 1);
  [[nodiscard]] size_t pos() const;
};

// src/web/html/tokenizer.hpp                      -- tâche 2, forme réduite
// ⚠️ QUATRE ALTERNATIVES ICI, SIX À LA TÂCHE 5. `DoctypeToken` et
// `CommentToken` n'existent PAS encore : le harnais des oracles ci-dessous
// n'aplatit donc que ces quatre-là, et la tâche 5 lui ajoute les deux
// branches manquantes -- dans `tests/html_oracles.hpp`, le seul fichier
// qu'elle ait à toucher côté harnais.
struct Attribute { std::string name, value; };
struct StartTagToken  { std::string name; std::vector<Attribute> attrs;
                        bool self_closing = false; size_t offset = 0, end = 0; };
struct EndTagToken    { std::string name; size_t offset = 0, end = 0; };
struct CharacterToken { char32_t ch = 0; size_t offset = 0, end = 0; };
struct EofToken       { size_t offset = 0, end = 0; };
using Token = std::variant<StartTagToken, EndTagToken, CharacterToken, EofToken>;
enum class Yield : uint8_t { Token, NeedInput, Interrupted, Done };
class Tokenizer {
 public:
  explicit Tokenizer(InputStream& in);
  [[nodiscard]] Yield next(Token& out, Interrupt& in);
};

// src/web/engine/interrupt.hpp                    -- J1, vérifié
class Interrupt {
 public:
  using Source = std::function<bool()>;
  explicit Interrupt(Source src = {});
  void poll();
  void request_stop();
  [[nodiscard]] bool stopped() const;
  void reset();
  static constexpr size_t kPollInterval = 256;
  size_t polls_for_tests() const;
};
```

- **Produit** (les tâches 5, 9 et 10 en dépendent) :

```cpp
// src/web/dom/write_outcome.hpp -- EN-TÊTE FEUILLE, il n'inclut que <cstdint>
namespace sshos::web::dom {
enum class WriteOutcome : uint8_t { Written, NoInsertionPoint, Quota };
}

// src/web/html/input_stream.hpp
  [[nodiscard]] dom::WriteOutcome write_at_insertion_point(std::string_view utf8);
  void push_insertion_point();
  void pop_insertion_point();
  [[nodiscard]] bool has_insertion_point() const;
  static constexpr size_t kMaxWrittenBytes = 8u * 1024u * 1024u;
  // Les quatre coutures de test. Sans set_compact_at_for_tests(), le rebasage
  // d'`insertion_points_` n'est atteint par AUCUN cas : 64 Kio consommés
  // pendant qu'une insertion est vivante n'arrivent jamais dans une fixture.
  void set_compact_at_for_tests(size_t bytes);
  [[nodiscard]] size_t compactions_for_tests() const;
  [[nodiscard]] size_t midbuffer_insertions_for_tests() const;
  [[nodiscard]] size_t written_for_tests() const;

// src/web/html/parser.hpp
  [[nodiscard]] dom::WriteOutcome document_write(std::string_view utf8);
  [[nodiscard]] bool has_insertion_point() const;

// tests/html_oracles.hpp
namespace oracles {
struct Rng { uint64_t s; uint64_t next(); uint32_t below(uint32_t n); };
// ⚠️ UN ÉNUMÉRATEUR NOMMÉ, JAMAIS `t.index()` : le variant passe de QUATRE à
// SIX alternatives à la tâche 5, et l'index de `CharacterToken` passerait
// silencieusement de 2 à 4. Un cas qui comparerait un index changerait de sens
// sans changer d'une ligne. (Détail à l'étape 1a.)
enum class Kind : uint8_t { Doctype, StartTag, EndTag, Comment, Character, Eof };
struct Flat { /* détaillée à l'étape 1a */ [[nodiscard]] bool same_value(const Flat& o) const; };
[[nodiscard]] Flat flatten(const sshos::web::html::Token& t);
struct FeedPlan { std::vector<size_t> slices; bool interrupt_always; size_t compact_at;
                  size_t write_at; std::string write; };
struct Run { std::vector<Flat> tokens; size_t midbuffer_insertions, compactions,
             interruptions, document_size, inserted_at; bool stuck; };
[[nodiscard]] Run drive(std::string_view doc, const FeedPlan& plan);
[[nodiscard]] std::string same_stream(const Run& a, const Run& b, bool avec_decalages);
[[nodiscard]] std::string check_partition(const Run& r);
[[nodiscard]] const std::vector<std::string>& corpus();
}
```

- [ ] **Étape 1 : écrire les tests qui échouent**

**1a — le harnais des trois oracles**

```cpp
// tests/html_oracles.hpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "web/engine/interrupt.hpp"
#include "web/html/input_stream.hpp"
#include "web/html/tokenizer.hpp"

// LE HARNAIS DES TROIS ORACLES DU §16.1, ÉCRIT AVANT LE TOKENISEUR COMPLET.
// Il vit dans tests/ et pas dans src/ : la comparaison de deux flux de jetons
// n'a aucun appelant de production, et un operator== sur html::Token dans src/
// serait une méthode née sans appelant -- le défaut apparu vingt-quatre fois
// sur ce projet.
namespace oracles {

// xorshift64*, JAMAIS rand() ni l'horloge : un échec doit se rejouer depuis sa
// seule graine.
struct Rng {
  uint64_t s;
  uint64_t next() {
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return s * 0x2545F4914F6CDD1DULL;
  }
  uint32_t below(uint32_t n) { return static_cast<uint32_t>(next() % n); }
};

// UN JETON APLATI ET COMPARABLE.
// ⚠️ LES DÉCALAGES SONT UN CHAMP À PART, ET C'EST TOUTE LA STRUCTURE DES
// ORACLES : O1 compare des VALEURS (« le même flux quel que soit le
// calendrier »), O3 compare des ÉTENDUES (« la partition »). Les mélanger
// ferait qu'un défaut de rebasage se présenterait comme un défaut
// d'ordonnancement, et on chercherait dans le mauvais fichier.
// ⚠️ `kind` EST UN ÉNUMÉRATEUR NOMMÉ, PAS `t.index()`. À la tâche 5 le variant
// passe de quatre à six alternatives et `CharacterToken` glisse de l'index 2 à
// l'index 4 : un cas qui comparerait `f.kind == 2` changerait de sens sans
// changer d'une ligne, et aucun compilateur ne le dirait. Les quatre champs
// `data`/`public_id`/`system_id`/`force_quirks` sont posés DÈS MAINTENANT et
// restent inertes jusqu'à la tâche 5 : ils ne coûtent rien, et les ajouter
// plus tard obligerait à retoucher `same_value()` et `show()`.
enum class Kind : uint8_t { Doctype, StartTag, EndTag, Comment, Character, Eof };

struct Flat {
  Kind kind = Kind::Eof;
  std::string name, data, public_id, system_id;
  char32_t ch = 0;
  bool self_closing = false, force_quirks = false;
  std::vector<std::pair<std::string, std::string>> attrs;
  size_t offset = 0, end = 0;

  [[nodiscard]] bool same_value(const Flat& o) const {
    return kind == o.kind && name == o.name && data == o.data &&
           public_id == o.public_id && system_id == o.system_id && ch == o.ch &&
           self_closing == o.self_closing && force_quirks == o.force_quirks &&
           attrs == o.attrs;
  }
  [[nodiscard]] std::string show() const {
    std::string s = "#" + std::to_string(static_cast<int>(kind)) +
                    " [" + std::to_string(offset) + "," +
                    std::to_string(end) + ")";
    if (!name.empty()) s += " <" + name + ">";
    if (ch != 0) s += " ch=U+" + std::to_string(static_cast<uint32_t>(ch));
    if (!data.empty()) s += " data=" + data;
    return s;
  }
};

// ⚠️ QUATRE BRANCHES, PARCE QUE LE VARIANT A QUATRE ALTERNATIVES À CETTE
// TÂCHE. LA TÂCHE 5 EN AJOUTE DEUX -- `DoctypeToken` et `CommentToken` -- ET
// C'EST LA SEULE LIGNE DE CE FICHIER QU'ELLE AIT À TOUCHER AVEC `corpus()`.
// Le `std::get_if` sur un type absent du variant ne compile pas : le garde
// est mécanique, pas une convention.
inline Flat flatten(const sshos::web::html::Token& t) {
  namespace h = sshos::web::html;
  Flat f;
  if (const auto* s = std::get_if<h::StartTagToken>(&t)) {
    f.kind = Kind::StartTag;
    f.name = s->name; f.self_closing = s->self_closing;
    for (const h::Attribute& a : s->attrs) f.attrs.emplace_back(a.name, a.value);
    f.offset = s->offset; f.end = s->end;
  } else if (const auto* e = std::get_if<h::EndTagToken>(&t)) {
    f.kind = Kind::EndTag;
    f.name = e->name; f.offset = e->offset; f.end = e->end;
  } else if (const auto* c = std::get_if<h::CharacterToken>(&t)) {
    f.kind = Kind::Character;
    f.ch = c->ch; f.offset = c->offset; f.end = c->end;
  } else if (const auto* e = std::get_if<h::EofToken>(&t)) {
    f.kind = Kind::Eof;
    f.offset = e->offset; f.end = e->end;
  }
  return f;
}

struct FeedPlan {
  // Les tailles successives des append(), CYCLIQUES. Vide = un seul bloc.
  std::vector<size_t> slices;
  // La source d'Interrupt rend vrai à CHAQUE consultation ; le pilote fait
  // reset() puis rappelle next(). Interrupt::poll() ne consulte qu'un passage
  // sur 256, donc la reprise est exercée tous les 256 octets consommés.
  bool interrupt_always = false;
  // 0 = le seuil de production (64 Kio). Sinon, ABAISSÉ pour qu'une compaction
  // ait lieu PENDANT qu'une insertion est vivante -- le seul chemin qui exerce
  // le rebasage d'insertion_points_.
  size_t compact_at = 0;
  // L'insertion d'O2 : dès que pos() atteint write_at, pousser un point
  // d'insertion, écrire `write`, dépiler.
  size_t write_at = 0;
  std::string write;
};

struct Run {
  std::vector<Flat> tokens;
  size_t midbuffer_insertions = 0;
  size_t compactions = 0;
  size_t interruptions = 0;
  size_t document_size = 0;
  size_t inserted_at = 0;
  // ⚠️ UN ORACLE À LUI TOUT SEUL : NeedInput sur un flux CLOS est un tokeniseur
  // qui ne lit pas closed(), c'est-à-dire LE défaut classique d'un tokeniseur
  // reprenable. Sans ce drapeau, le pilote bouclerait et le superviseur de
  // délai dirait « timeout », ce qui n'accuse personne.
  bool stuck = false;
};

inline Run drive(std::string_view doc, const FeedPlan& plan) {
  using sshos::web::Interrupt;
  using sshos::web::html::InputStream;
  using sshos::web::html::Token;
  using sshos::web::html::Tokenizer;
  using sshos::web::html::Yield;

  Run r;
  InputStream in;
  if (plan.compact_at != 0) in.set_compact_at_for_tests(plan.compact_at);
  Tokenizer tok(in);
  Interrupt intr(plan.interrupt_always ? Interrupt::Source([] { return true; })
                                       : Interrupt::Source());

  size_t fed = 0, slice_i = 0;
  const bool avec_ecriture = !plan.write.empty();
  auto feed_more = [&]() {
    if (fed >= doc.size()) { in.close(); return; }
    size_t n = doc.size() - fed;
    if (!plan.slices.empty()) {
      n = plan.slices[slice_i++ % plan.slices.size()];
      if (n == 0) n = 1;
      if (n > doc.size() - fed) n = doc.size() - fed;
    }
    in.append(doc.substr(fed, n));
    fed += n;
    if (fed >= doc.size()) in.close();
  };

  // ⚠️ LA LETTRE D'O2 : « ALIMENTER D EN ENTIER ». La queue après write_at est
  // alors DÉJÀ en tampon et NON consommée, donc l'insertion tombe à
  // `at < buf_.size()` et fait un vrai memmove. Sans ça, l'oracle dégénère en
  // append nu -- l'une des deux formes dégénérées nommées au §16.1.
  if (avec_ecriture) { in.append(doc); fed = doc.size(); in.close(); }

  bool ecrit = false;
  for (;;) {
    if (avec_ecriture && !ecrit && in.pos() >= plan.write_at) {
      in.push_insertion_point();
      r.inserted_at = in.pos();
      (void)in.write_at_insertion_point(plan.write);
      in.pop_insertion_point();
      ecrit = true;
    }
    Token t;
    const Yield y = tok.next(t, intr);
    if (y == Yield::Token) { r.tokens.push_back(flatten(t)); continue; }
    if (y == Yield::Interrupted) { ++r.interruptions; intr.reset(); continue; }
    if (y == Yield::NeedInput) {
      if (in.closed()) { r.stuck = true; break; }
      feed_more();
      continue;
    }
    break;   // Yield::Done
  }
  r.midbuffer_insertions = in.midbuffer_insertions_for_tests();
  r.compactions = in.compactions_for_tests();
  r.document_size = doc.size() + (ecrit ? plan.write.size() : 0);
  return r;
}

// Rend une chaîne VIDE en cas d'accord, un diagnostic sinon : CHECK_EQ sur des
// std::string imprime la différence, ce qu'un CHECK(bool) ne fait pas.
inline std::string same_stream(const Run& a, const Run& b, bool avec_decalages) {
  if (a.tokens.size() != b.tokens.size()) {
    return "tailles : " + std::to_string(a.tokens.size()) + " vs " +
           std::to_string(b.tokens.size());
  }
  for (size_t i = 0; i < a.tokens.size(); ++i) {
    if (!a.tokens[i].same_value(b.tokens[i])) {
      return "jeton " + std::to_string(i) + " : " + a.tokens[i].show() + " vs " +
             b.tokens[i].show();
    }
    if (avec_decalages &&
        (a.tokens[i].offset != b.tokens[i].offset || a.tokens[i].end != b.tokens[i].end)) {
      return "etendue " + std::to_string(i) + " : " + a.tokens[i].show() + " vs " +
             b.tokens[i].show();
    }
  }
  return {};
}

inline std::string check_partition(const Run& r) {
  if (r.tokens.empty()) return "aucun jeton : le flux n'a meme pas rendu un EofToken";
  if (r.tokens.front().offset != 0) {
    return "tok[0].offset = " + std::to_string(r.tokens.front().offset) + ", attendu 0";
  }
  for (size_t i = 0; i + 1 < r.tokens.size(); ++i) {
    if (r.tokens[i].end != r.tokens[i + 1].offset) {
      return "trou/chevauchement en " + std::to_string(i) + " : " + r.tokens[i].show() +
             " puis " + r.tokens[i + 1].show();
    }
  }
  if (r.tokens.back().end != r.document_size) {
    return "tok.back().end = " + std::to_string(r.tokens.back().end) + ", taille = " +
           std::to_string(r.document_size);
  }
  return {};
}

// LE CORPUS. À la tâche 4 il n'emploie que ce que le tokeniseur RÉDUIT de la
// tâche 2 sait faire (texte, balise ouvrante, attributs, balise fermante) : un
// oracle qui échoue parce que le code n'existe pas encore ne prouve rien.
// ⚠️ LA TÂCHE 5 L'ÉLARGIT ICI MÊME -- commentaires, DOCTYPE, RAWTEXT,
// références de caractères -- et n'a AUCUN autre fichier à toucher.
inline const std::vector<std::string>& corpus() {
  static const std::vector<std::string> c = {
      "",
      "a",
      "<p>a</p>",
      "<p class=\"x y\" id=z>bonjour</p><p>deux</p>",
      "<div a=1 b='2' c>texte avec des espaces</div>",
      "<p>" + std::string(4096, 'x') + "</p>",
      "<a href=/suite>lien</a> et du texte apres",
      "<p><p><p>trois ouvertures sans fermeture",
      "</p>fermante orpheline",
      "<img/><br />",
  };
  return c;
}

}  // namespace oracles
```

**1b — les cas des trois oracles**

```cpp
// tests/test_web_html_oracles.cpp
#include <cstdio>
#include <string>

#include "harness.hpp"
#include "html_oracles.hpp"

TEST(web_html_oracle_o1_the_token_stream_ignores_the_feed_schedule) {
  // CE QU'IL TUE : tout état laissé dans une variable LOCALE à travers un
  // `return` -- le défaut qu'un tokeniseur suspendable INVENTE -- et toute
  // comparaison multi-octets qui ne lit pas closed().
  for (const std::string& doc : oracles::corpus()) {
    const oracles::Run ref = oracles::drive(doc, {});
    CHECK(!ref.stuck);
    oracles::FeedPlan un_octet;
    un_octet.slices = {1};
    oracles::FeedPlan irregulier;
    irregulier.slices = {3, 1, 7, 2, 11, 1, 5};
    const oracles::Run a = oracles::drive(doc, un_octet);
    const oracles::Run b = oracles::drive(doc, irregulier);
    CHECK(!a.stuck);
    CHECK(!b.stuck);
    CHECK_EQ(oracles::same_stream(ref, a, /*avec_decalages=*/true), std::string());
    CHECK_EQ(oracles::same_stream(ref, b, /*avec_decalages=*/true), std::string());
  }
}

TEST(web_html_oracle_o1_the_token_stream_ignores_interruptions) {
  for (const std::string& doc : oracles::corpus()) {
    const oracles::Run ref = oracles::drive(doc, {});
    oracles::FeedPlan hache;
    hache.slices = {5, 1, 3};
    hache.interrupt_always = true;
    const oracles::Run a = oracles::drive(doc, hache);
    CHECK(!a.stuck);
    CHECK_EQ(oracles::same_stream(ref, a, true), std::string());
  }
  // ⚠️ ET LA REPRISE DOIT AVOIR EU LIEU. Un `Interrupt` qui ne coupe jamais
  // rendrait ce cas vert sans rien exercer : c'est exactement le test
  // complaisant que le §16.3 interdit.
  oracles::FeedPlan hache;
  hache.interrupt_always = true;
  const oracles::Run gros = oracles::drive(std::string(20000, 'x'), hache);
  CHECK(gros.interruptions > 0);
}

TEST(web_html_oracle_o1_the_token_stream_ignores_compaction) {
  // kCompactAt abaissé à 64 octets : un document de quelques kilo-octets
  // compacte des dizaines de fois pendant sa tokenisation.
  for (const std::string& doc : oracles::corpus()) {
    const oracles::Run ref = oracles::drive(doc, {});
    oracles::FeedPlan serre;
    serre.slices = {17};
    serre.compact_at = 64;
    const oracles::Run a = oracles::drive(doc, serre);
    CHECK(!a.stuck);
    CHECK_EQ(oracles::same_stream(ref, a, true), std::string());
  }
  oracles::FeedPlan serre;
  serre.slices = {17};
  serre.compact_at = 64;
  const oracles::Run gros = oracles::drive("<p>" + std::string(8000, 'a') + "</p>", serre);
  CHECK(gros.compactions > 0);   // sinon le cas ci-dessus ne prouve rien
}

TEST(web_html_oracle_o2_an_insertion_equals_the_concatenated_document) {
  // POUR TOUT DOCUMENT D ET TOUTE CHAÎNE **NON VIDE** B : alimenter D EN
  // ENTIER, tokeniser jusqu'à `s`, écrire B au point d'insertion, reprendre.
  // Le flux doit être identique à celui d'une tokenisation d'un seul bloc de
  // D[0,s) + B + D[s,·).
  const std::string d = "<p>avant</p><p>apres</p>";
  const std::string b = "<b>ins</b>";
  size_t mid_total = 0;
  for (size_t s = 0; s <= d.size(); ++s) {
    oracles::FeedPlan plan;
    plan.write = b;
    plan.write_at = s;
    const oracles::Run avec = oracles::drive(d, plan);
    CHECK(!avec.stuck);
    mid_total += avec.midbuffer_insertions;
    const std::string concat = d.substr(0, avec.inserted_at) + b + d.substr(avec.inserted_at);
    const oracles::Run ref = oracles::drive(concat, {});
    // ⚠️ LES DÉCALAGES SONT COMPARÉS AUSSI, ET C'EST PLUS FORT QUE LE §16.1.
    // La spec autorise une DIFFÉRENCE de décalages (« les octets insérés
    // héritent du décalage du point d'insertion ») : cette clause a été écrite
    // pour un tampon en CORDE. Avec un tampon PLAT et pos() = base_ + indice,
    // insérer à `at` renumérote la queue exactement comme la concaténation le
    // ferait, et les deux flux coïncident au décalage près de RIEN. Si cette
    // assertion tombe, c'est un DÉFAUT d'insert_at(), pas une licence pour
    // relâcher l'oracle.
    CHECK_EQ(oracles::same_stream(ref, avec, /*avec_decalages=*/true), std::string());
  }
  // ⚠️ LA PARADE MÉCANIQUE DU §16.1, ET ELLE N'EST PAS DÉCORATIVE. Une
  // insertion qui tombe toujours à buf_.size() est un `append` NU : jamais un
  // memmove, jamais un rebasage, et l'oracle passe au vert en ne prouvant
  // rien. UN LOT OÙ CE COMPTEUR RESTE À ZÉRO ÉCHOUE.
  std::fprintf(stderr, "  [O2] insertions a `at < buf_.size()` : %zu sur %zu positions\n",
               mid_total, d.size() + 1);
  CHECK(mid_total > 0);
}

TEST(web_html_oracle_o2_two_writes_come_out_in_order) {
  // LA LOI D'ORDRE. DEUX DES TROIS CONCEPTIONS INDÉPENDANTES ont inséré
  // bêtement à pos_ sans avancer le point d'insertion : elles sortaient
  // « gras<b> ».
  sshos::web::html::InputStream in;
  in.append("Z");
  in.push_insertion_point();
  CHECK(in.write_at_insertion_point("<b>") == sshos::web::dom::WriteOutcome::Written);
  CHECK(in.write_at_insertion_point("gras") == sshos::web::dom::WriteOutcome::Written);
  in.pop_insertion_point();
  in.close();
  std::string lu;
  for (int c = in.next(); c >= 0; c = in.next()) lu += static_cast<char>(c);
  CHECK_EQ(lu, std::string("<b>grasZ"));
}

TEST(web_html_oracle_o2_concatenation_equals_two_writes) {
  // LA LOI DE CONCATÉNATION, gratuite : write("A"); write("B") == write("AB").
  const std::string d = "<p>avant</p><p>apres</p>";
  oracles::FeedPlan un;
  un.write = "AB";
  un.write_at = 8;
  oracles::FeedPlan ref;
  ref.write = "AB";
  ref.write_at = 8;
  const oracles::Run a = oracles::drive(d, un);
  const oracles::Run b = oracles::drive(d, ref);
  CHECK_EQ(oracles::same_stream(a, b, true), std::string());
  // Et la version « deux écritures », menée à la main sur le flux nu.
  sshos::web::html::InputStream s1, s2;
  s1.append("Q"); s1.push_insertion_point();
  (void)s1.write_at_insertion_point("A");
  (void)s1.write_at_insertion_point("B");
  s2.append("Q"); s2.push_insertion_point();
  (void)s2.write_at_insertion_point("AB");
  s1.close(); s2.close();
  std::string l1, l2;
  for (int c = s1.next(); c >= 0; c = s1.next()) l1 += static_cast<char>(c);
  for (int c = s2.next(); c >= 0; c = s2.next()) l2 += static_cast<char>(c);
  CHECK_EQ(l1, l2);
}

TEST(web_html_oracle_o2_an_insertion_survives_a_compaction) {
  // LE SEUL CHEMIN QUI EXERCE LE REBASAGE D'insertion_points_ : une compaction
  // PENDANT qu'une insertion est vivante. kCompactAt est abaissé exprès ; à sa
  // valeur de production (64 Kio) aucune fixture ne l'atteindrait.
  const std::string d = "<p>" + std::string(2000, 'a') + "</p><p>fin</p>";
  oracles::FeedPlan plan;
  plan.compact_at = 128;
  plan.write = "<b>ins</b>";
  plan.write_at = 1500;
  const oracles::Run avec = oracles::drive(d, plan);
  CHECK(!avec.stuck);
  CHECK(avec.compactions > 0);            // sinon le cas ne prouve rien
  CHECK(avec.midbuffer_insertions > 0);   // sinon c'est un append nu
  const std::string concat =
      d.substr(0, avec.inserted_at) + plan.write + d.substr(avec.inserted_at);
  CHECK_EQ(oracles::same_stream(oracles::drive(concat, {}), avec, true), std::string());
}

TEST(web_html_oracle_o3_the_spans_partition_the_document) {
  // UNE SEULE ASSERTION, ET C'EST ELLE QUI REND LES DÉCALAGES DIGNES DE
  // CONFIANCE POUR text_in_range(). Ce qu'elle tue : la compaction qui oublie
  // de rebaser.
  for (const std::string& doc : oracles::corpus()) {
    if (doc.empty()) continue;   // un document vide n'a qu'un EofToken en [0,0)
    for (const oracles::FeedPlan& plan :
         {oracles::FeedPlan{}, oracles::FeedPlan{{1}, false, 0, 0, {}},
          oracles::FeedPlan{{13}, true, 64, 0, {}}}) {
      const oracles::Run r = oracles::drive(doc, plan);
      CHECK(!r.stuck);
      CHECK_EQ(oracles::check_partition(r), std::string());
    }
  }
}

TEST(web_html_oracle_o3_the_spans_partition_the_document_under_insertion) {
  // LA DÉGRADATION ANNONCÉE PAR LE §16.1 (« non décroissante ») N'A PAS LIEU :
  // le tampon est PLAT, l'insertion renumérote la queue, et la partition reste
  // EXACTE, sur [0, |D| + |B|). Exercé, et non supposé.
  const std::string d = "<p>un</p><p>deux</p><p>trois</p>";
  for (size_t s = 1; s < d.size(); ++s) {
    oracles::FeedPlan plan;
    plan.write = "<i>x</i>";
    plan.write_at = s;
    plan.compact_at = 96;
    const oracles::Run r = oracles::drive(d, plan);
    CHECK(!r.stuck);
    CHECK_EQ(oracles::check_partition(r), std::string());
  }
}
```

**1c — les cas unitaires d'`InputStream`**

```cpp
// tests/test_web_html.cpp -- ajouts
using sshos::web::dom::WriteOutcome;
using sshos::web::html::InputStream;

namespace {
std::string vider(InputStream& in) {
  std::string s;
  for (int c = in.next(); c >= 0; c = in.next()) s += static_cast<char>(c);
  return s;
}
}  // namespace

TEST(web_html_input_stream_a_write_without_an_insertion_point_is_refused) {
  // LE RETOUR TERNAIRE, ET POURQUOI CE N'EST PAS UN bool : `NoInsertionPoint`
  // veut dire « hors analyse », donc document.open() implicite au J3. Un
  // booléen ne peut pas l'exprimer, et le type de RETOUR est justement ce
  // qu'on ne peut pas changer après coup sans toucher chaque liaison.
  InputStream in;
  in.append("abc");
  CHECK(!in.has_insertion_point());
  CHECK(in.write_at_insertion_point("x") == WriteOutcome::NoInsertionPoint);
  in.close();
  CHECK_EQ(vider(in), std::string("abc"));
}

TEST(web_html_input_stream_the_insertion_point_is_a_stack_not_a_slot) {
  // ⚠️ LE WHATWG EXIGE DE SAUVER ET RESTAURER LE POINT D'INSERTION AUTOUR DE
  // L'EXÉCUTION D'UN SCRIPT (« let the old insertion point have the same value
  // as the current insertion point »). Une std::optional unique perd le point
  // du script ENGLOBANT, et le write suivant atterrit au mauvais endroit -- en
  // silence.
  InputStream in;
  in.append("0123456789");
  CHECK_EQ(in.next(), int('0'));
  in.push_insertion_point();               // point EXTERIEUR, a l'indice 1
  CHECK_EQ(in.next(), int('1'));
  CHECK_EQ(in.next(), int('2'));
  in.push_insertion_point();               // point INTERIEUR, a l'indice 3
  (void)in.write_at_insertion_point("I");
  in.pop_insertion_point();
  CHECK(in.has_insertion_point());         // l'exterieur est TOUJOURS la
  (void)in.write_at_insertion_point("E");
  in.pop_insertion_point();
  CHECK(!in.has_insertion_point());
  in.close();
  // « E » est allé à l'indice 1, « I » à l'indice 3 : le point extérieur n'a
  // pas été écrasé par le point intérieur.
  CHECK_EQ(vider(in), std::string("E3I456789"));
}

TEST(web_html_input_stream_an_insertion_never_moves_a_consumed_byte) {
  // LE THÉORÈME DE STABILITÉ (§4.6). C'est lui, et lui seul, qui autorise un
  // tampon PLAT et permet à SourcePos{size_t} -- figé au J1, consommé par
  // text_in_range() et source_at() -- de survivre à document.write.
  InputStream in;
  in.append("abcdefgh");
  std::string consomme;
  for (int i = 0; i < 4; ++i) consomme += static_cast<char>(in.next());
  const size_t avant = in.pos();
  in.push_insertion_point();
  (void)in.write_at_insertion_point("ZZZ");
  in.pop_insertion_point();
  CHECK_EQ(in.pos(), avant);               // le curseur n'a pas bougé
  in.unconsume(4);
  in.close();
  const std::string tout = vider(in);
  CHECK_EQ(tout.substr(0, 4), consomme);   // les octets consommés sont INTACTS
  CHECK_EQ(tout, std::string("abcdZZZefgh"));
}

TEST(web_html_input_stream_a_write_beyond_the_quota_is_refused) {
  // kMaxWrittenBytes est PUBLIQUE pour qu'un cas construise une charge
  // EXACTEMENT à la limite, comme kMaxDataUrlBytes.
  // ⚠️ VALEUR PROVISOIRE, NON MESURÉE, ET DÉCLARÉE TELLE : elle borne un coût
  // en O(queue non consommée) PAR ÉCRITURE, et le J2 n'a AUCUN producteur
  // d'écriture. Mesure au J3, protocole de kMaxFileBytes. Ne pas la citer
  // comme un fait : le premier relevé de kMaxFileBytes avait gravé
  // « 230,0 ms » alors que c'était du bruit.
  InputStream in;
  in.append("x");
  in.push_insertion_point();
  const std::string gros(InputStream::kMaxWrittenBytes - 4, 'a');
  CHECK(in.write_at_insertion_point(gros) == WriteOutcome::Written);
  CHECK(in.write_at_insertion_point("abcd") == WriteOutcome::Written);
  CHECK_EQ(in.written_for_tests(), InputStream::kMaxWrittenBytes);
  CHECK(in.write_at_insertion_point("e") == WriteOutcome::Quota);
}

TEST(web_html_input_stream_compaction_rebases_the_cursor) {
  // REBASAGE (1) : `pos_`. C'EST LE DÉFAUT CONNU DE FrameReader::compact()
  // (common/framing.cpp:24 et :43), une couche plus bas.
  InputStream in;
  in.set_compact_at_for_tests(80);
  in.append(std::string(300, 'a') + "FIN");
  in.close();
  const std::string lu = vider(in);
  CHECK(in.compactions_for_tests() > 0);
  CHECK_EQ(lu.size(), size_t{303});
  CHECK_EQ(lu.substr(300), std::string("FIN"));
}

TEST(web_html_input_stream_compaction_rebases_the_document_offset) {
  // REBASAGE (2) : `base_`, pour que pos() continue de rendre un décalage
  // DOCUMENT. Sans lui, pos() REPART EN ARRIÈRE à chaque compaction, et O3
  // tombe -- mais O3 seul ne dirait pas LAQUELLE des trois lignes manque.
  InputStream in;
  in.set_compact_at_for_tests(80);
  in.append(std::string(500, 'a'));
  in.close();
  size_t attendu = 0;
  for (int c = in.next(); c >= 0; c = in.next()) {
    ++attendu;
    CHECK_EQ(in.pos(), attendu);
  }
  CHECK(in.compactions_for_tests() > 0);
  CHECK_EQ(in.pos(), size_t{500});
}

TEST(web_html_input_stream_compaction_rebases_a_live_insertion_point) {
  // REBASAGE (3) : chaque entrée d'`insertion_points_`. OUBLIER LA TROISIÈME
  // EST LE MÊME DÉFAUT QUE (1), UNE COUCHE PLUS BAS, et il ne se voit qu'avec
  // une insertion NON VIDE VIVANTE au moment de la compaction -- c'est
  // exactement pourquoi kCompactAt s'abaisse sous test.
  InputStream in;
  in.set_compact_at_for_tests(80);
  in.append(std::string(200, 'a') + "MARQUE" + std::string(200, 'b'));
  for (int i = 0; i < 200; ++i) (void)in.next();
  in.push_insertion_point();                 // vivant PENDANT ce qui suit
  for (int i = 0; i < 6; ++i) (void)in.next();
  CHECK(in.compactions_for_tests() > 0);
  CHECK(in.write_at_insertion_point("ICI") == WriteOutcome::Written);
  in.pop_insertion_point();
  in.close();
  const std::string reste = vider(in);
  // L'écriture visait l'indice 200, pas 200 - (ce qui a été compacté).
  CHECK_EQ(reste.substr(0, 3 + 6), std::string("ICIMARQUE"));
}

TEST(web_html_input_stream_compaction_keeps_unconsume_working) {
  // LA MARGE DE RECONSOMMATION. « Reconsume in state X » est la respiration du
  // tokeniseur : compacter jusqu'à pos_ EXACTEMENT rendrait unconsume(1)
  // impossible juste après. La marge la couvre, et sa taille est justifiée
  // dans input_stream.hpp.
  InputStream in;
  in.set_compact_at_for_tests(80);
  in.append(std::string(500, 'a') + "Z");
  in.close();
  for (int i = 0; i < 400; ++i) (void)in.next();
  const size_t p = in.pos();
  in.unconsume(1);
  CHECK_EQ(in.pos(), p - 1);
  CHECK_EQ(in.next(), int('a'));
  CHECK(in.compactions_for_tests() > 0);
}

TEST(web_html_input_stream_peek_past_the_end_is_not_the_end_of_the_document) {
  // ⚠️ -1 NE VEUT PAS DIRE « fin du document » : il faut lire closed() pour
  // trancher. Un tokeniseur qui ne le fait pas ÉCHOUE TOUTE COMPARAISON
  // MULTI-OCTETS À UNE FRONTIÈRE DE TRANCHE (`<!DOCTYPE`, `<!--`,
  // `</scr`+`ipt>`). C'est LE défaut classique d'un tokeniseur reprenable.
  InputStream in;
  in.append("<!");
  CHECK_EQ(in.peek(0), int('<'));
  CHECK_EQ(in.peek(1), int('!'));
  CHECK_EQ(in.peek(2), -1);
  CHECK(!in.closed());        // ... et pourtant le document n'est PAS fini
  in.append("--");
  CHECK_EQ(in.peek(2), int('-'));
  in.close();
  CHECK_EQ(in.peek(4), -1);
  CHECK(in.closed());         // MAINTENANT -1 veut dire la fin
}

TEST(web_html_input_stream_append_after_close_is_ignored_but_a_write_is_not) {
  // close() dit « plus rien ne VIENDRA » -- du réseau. Un document.write au
  // point d'insertion n'est pas du réseau : il vient du document lui-même, et
  // le WHATWG l'autorise pendant toute l'analyse. Confondre les deux gèlerait
  // le J3 sur une page dont le dernier script écrit.
  InputStream in;
  in.append("ab");
  in.close();
  in.append("IGNORE");
  in.push_insertion_point();
  CHECK(in.write_at_insertion_point("W") == WriteOutcome::Written);
  in.pop_insertion_point();
  CHECK_EQ(vider(in), std::string("Wab"));
}

TEST(web_html_parser_document_write_without_an_insertion_point_says_so) {
  // LA PORTE DE document.write(), branchée sur DomHost::set_write_hook() au J3.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  CHECK(!p.has_insertion_point());
  CHECK(p.document_write("<b>x</b>") == WriteOutcome::NoInsertionPoint);
}
```

- [ ] **Étape 2 : les lancer et constater l'échec**

Lancer :

```bash
cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_
```

Attendu : **ÉCHEC de compilation** —
`error: 'class sshos::web::html::InputStream' has no member named 'push_insertion_point'`,
puis `… no member named 'set_compact_at_for_tests'`, puis
`… no member named 'document_write'` dans `parser.hpp`. Une fois les déclarations posées avec
des corps vides, à l'exécution :

```
  FAIL tests/test_web_html_oracles.cpp:NN  CHECK_EQ(oracles::same_stream(ref, avec, true), std::string())
       obtenu = "tailles : 12 vs 8"
       attendu = ""
  FAIL tests/test_web_html_oracles.cpp:NN  CHECK(mid_total > 0)
```

et, pour `web_html_input_stream_the_insertion_point_is_a_stack_not_a_slot` :

```
       obtenu = "123456789"
       attendu = "E3I456789"
```

- [ ] **Étape 3 : l'implémentation minimale**

**3a bis — `src/web/dom/write_outcome.hpp`, l'en-tête feuille du §4.2**

```cpp
// src/web/dom/write_outcome.hpp -- EN-TÊTE FEUILLE, il n'inclut que <cstdint>.
// TROIS ISSUES, PAS UN `bool`. document.write hors analyse implique un
// document.open() -- jeter le document et repartir -- et un booléen ne peut
// pas l'exprimer. Le type de RETOUR est justement ce qu'on ne peut pas changer
// après coup sans toucher chaque liaison écrite d'ici là ; il coûte zéro
// aujourd'hui.
//
// ⚠️ IL VIT DANS web/dom ET NON DANS web/html, ET C'EST LA RÈGLE DE COUCHES QUI
// LE DÉCIDE : DomHost::WriteHook le nommera dans sa signature (tâche 10), et
// web/dom -> web/html est une arête INTERDITE (couches.py). L'inverse --
// web/html -> web/dom -- est autorisée et déjà empruntée par TreeBuilder, donc
// input_stream.hpp et parser.hpp l'incluent sans rien coûter. La conception
// écrivait `std::function<html::WriteOutcome(...)>` sous un commentaire
// affirmant que le std::function existait « exactement parce que web/dom n'a
// pas le droit de connaître web/html » : nommer html::WriteOutcome EST
// connaître web/html, et couches.py l'aurait rejeté à la première exécution.
#pragma once
#include <cstdint>

namespace sshos::web::dom {
enum class WriteOutcome : uint8_t {
  Written,           // inséré au point d'insertion
  NoInsertionPoint,  // hors analyse -> document.open() implicite (J3)
  Quota,             // kMaxWrittenBytes franchi -> ignoré
};
}  // namespace sshos::web::dom
```

**3a — `src/web/html/input_stream.hpp`**

```cpp
 public:
  // AJOUTE DES OCTETS AU POINT D'INSERTION -- devant tout ce qui n'est pas
  // encore consommé, derrière tout ce qui l'est. LA PORTE DE document.write().
  //
  // ⚠️ ORPHELINE DÉCLARÉE (§15.1, n° 1). SON FUTUR APPELANT DE PRODUCTION :
  // `DomHost::call_method(n, "write", …)` -> `HtmlParser::document_write()`,
  // au **J3**, quand `web/bind` existera. INDIFFÉRABLE : c'est elle qui DÉCIDE
  // la représentation du tampon. Tampon plat + point d'insertion => théorème de
  // stabilité => `SourcePos{size_t}` (figé au J1) survit. La reporter, c'est
  // écrire le tokeniseur contre un string_view immuable puis découvrir au J3
  // qu'une insertion invalide chaque SourceSpan et chaque col_source -- donc
  // réécrire SourcePos, donc Page, donc renderer.cpp, donc la sélection.
  // ⚠️ RETIRER CE PARAGRAPHE le jour où `web/bind` l'appelle.
  //
  // ⚠️ LE POINT D'INSERTION AVANCE DE utf8.size() APRÈS L'ÉCRITURE. C'est la
  // sémantique WHATWG (« insérer juste AVANT le point d'insertion »), et elle
  // se rate SILENCIEUSEMENT si on insère bêtement à pos_ :
  // write("<b>"); write("gras") sortirait alors « gras<b> ». DEUX des trois
  // conceptions indépendantes ont fait exactement cette faute.
  // Cas : web_html_oracle_o2_two_writes_come_out_in_order
  [[nodiscard]] dom::WriteOutcome write_at_insertion_point(std::string_view utf8);

  // OUVRE / FERME LE POINT D'INSERTION.
  // ⚠️ C'EST UNE PILE, PAS UNE CASE. Le WHATWG exige de SAUVER et RESTAURER le
  // point d'insertion autour de l'exécution d'un script : un document.write
  // imbriqué a besoin de la pile. Une std::optional unique perd le point du
  // script englobant, et le write suivant atterrit au mauvais endroit -- en
  // silence.
  // ⚠️ ORPHELINES DÉCLARÉES, MÊME ENTRÉE QUE CI-DESSUS. Appelant de
  // production : `HtmlParser::pump()` sur `Action::RunScript` (push) et
  // `HtmlParser::resume_after_script()` (pop), **tâche 9** -- la branche
  // `RunScript` n'a pas encore de producteur. RETIRER CE PARAGRAPHE alors.
  void push_insertion_point();
  void pop_insertion_point();
  [[nodiscard]] bool has_insertion_point() const;

  // LA BORNE DE document.write(), symétrique de Loader::kMaxFileBytes.
  // ⚠️ VALEUR PROVISOIRE, NON MESURÉE, ET DÉCLARÉE TELLE : elle borne un coût
  // en O(queue non consommée) par écriture. À MESURER AU J3 avec le protocole
  // de kMaxFileBytes -- dix passes, minimum ET maximum rapportés SÉPARÉMENT --
  // avant d'être citée comme un fait.
  static constexpr size_t kMaxWrittenBytes = 8u * 1024u * 1024u;

  // LES QUATRE COUTURES DE TEST, suffixées `_for_tests` selon la convention du
  // dépôt : le second passage de balayage.py signale une API `_for_tests` que
  // plus aucun test n'appelle, un nom nu échapperait aux DEUX passages.
  // ⚠️ set_compact_at_for_tests() N'EST PAS UN CONFORT : à 64 Kio, AUCUNE
  // fixture n'atteint une compaction pendant qu'une insertion est vivante,
  // donc le rebasage (3) n'aurait aucun cas discriminant. C'est la spec qui
  // l'exige (§16.1, O2).
  void set_compact_at_for_tests(size_t bytes) { compact_at_ = bytes; }
  [[nodiscard]] size_t compactions_for_tests() const { return compactions_; }
  [[nodiscard]] size_t midbuffer_insertions_for_tests() const { return midbuffer_; }
  [[nodiscard]] size_t written_for_tests() const { return written_; }

 private:
  // LA PORTE PRIVÉE UNIQUE DES DEUX INSERTIONS.
  // LE THÉORÈME : `at >= pos_` TOUJOURS. Aucun octet déjà consommé ne bouge,
  // donc aucune étendue source déjà remise au DOM ou à la liste d'affichage ne
  // devient fausse.
  // ⚠️ ET IL N'Y A PAS DE GARDE `if (at < pos_)` : elle n'aurait AUCUN
  // producteur. append() vise buf_.size() ; write_at_insertion_point() vise un
  // point poussé à pos_ et qui ne fait qu'avancer, et rien ne consomme entre
  // un push et son pop (pump() n'est jamais réentrée, §4.5). Une garde que
  // rien ne discrimine se DÉCLARE, elle ne s'écrit pas.
  // Cas : web_html_input_stream_an_insertion_never_moves_a_consumed_byte
  void insert_at(size_t at, std::string_view utf8);

  // COMPACTION au-delà de compact_at_.
  // ⚠️ TROIS CHOSES DOIVENT ÊTRE REBASÉES, PAS UNE. `pos_` (c'est LE défaut
  // connu de FrameReader::compact(), common/framing.cpp:24 et :43), MAIS AUSSI
  // `base_` -- pour que pos() continue de rendre un décalage DOCUMENT -- ET
  // chaque entrée de insertion_points_.
  void compact();

  static constexpr size_t kCompactAt = 64u * 1024u;

  // LA MARGE DE RECONSOMMATION, ET SA TAILLE EST CALCULÉE, PAS CHOISIE.
  // « Reconsume in state X » ne recule jamais que d'UN octet ; le seul autre
  // retour en arrière du tokeniseur est le flush du « temporary buffer » d'une
  // référence de caractères, borné par le plus long nom de la table --
  // `CounterClockwiseContourIntegral;`, 32 octets (tâche 5). 64 couvre les
  // deux avec le double de marge. Compacter jusqu'à `pos_` EXACTEMENT rendrait
  // unconsume(1) impossible juste après un next().
  static constexpr size_t kUnconsumeMargin = 64;

  std::string buf_;
  size_t pos_ = 0;                          // curseur DANS buf_
  size_t base_ = 0;                         // décalage document de buf_[0]
  size_t written_ = 0;
  size_t compact_at_ = kCompactAt;
  size_t compactions_ = 0;
  size_t midbuffer_ = 0;                    // la statistique d'O2
  std::vector<size_t> insertion_points_;    // indices DANS buf_
  bool closed_ = false;
```

**3b — `src/web/html/input_stream.cpp`**

```cpp
void InputStream::append(std::string_view utf8) {
  if (closed_) return;                  // close() dit « plus rien ne viendra »
  insert_at(buf_.size(), utf8);
}

void InputStream::insert_at(size_t at, std::string_view utf8) {
  if (utf8.empty()) return;
  // LA STATISTIQUE D'O2, ET C'EST UNE PARADE MÉCANIQUE, PAS UNE MÉTRIQUE.
  // Une insertion qui tombe toujours à buf_.size() est un `append` NU : jamais
  // un memmove de queue, jamais un rebasage. Le fuzzeur la rapporte, et un lot
  // où elle reste à zéro ÉCHOUE.
  if (at < buf_.size()) ++midbuffer_;
  buf_.insert(at, utf8);
  // ⚠️ `>=` ET NON `>`, ET C'EST LA LOI D'ORDRE : le point d'insertion vaut
  // exactement `at`, il doit avancer de utf8.size() pour que le write SUIVANT
  // tombe DERRIÈRE celui-ci. C'est la faute que deux des trois conceptions ont
  // commise en insérant à pos_ sans avancer.
  // ⚠️ CONSÉQUENCE POUR UN append() : un point d'insertion posé exactement à
  // buf_.size() avancerait aussi. Ce cas n'a AUCUN producteur au J2 ni au J3 --
  // les branches NeedInput et AwaitingScript de HtmlPage::layout() (§7.6) sont
  // mutuellement exclusives, donc rien n'appende pendant qu'un script tourne.
  // Au J5a, quand les tranches viendront de la socket, c'est ICI qu'il faudra
  // distinguer les deux règles, et le cas qui l'exigera est
  // « un octet arrive du réseau pendant qu'un script écrit ».
  for (size_t& ip : insertion_points_) {
    if (ip >= at) ip += utf8.size();
  }
}

dom::WriteOutcome InputStream::write_at_insertion_point(std::string_view utf8) {
  if (insertion_points_.empty()) return dom::WriteOutcome::NoInsertionPoint;
  if (written_ + utf8.size() > kMaxWrittenBytes) return dom::WriteOutcome::Quota;
  written_ += utf8.size();
  insert_at(insertion_points_.back(), utf8);   // insert_at fait AVANCER le point
  return dom::WriteOutcome::Written;
}

void InputStream::push_insertion_point() { insertion_points_.push_back(pos_); }

void InputStream::pop_insertion_point() {
  // ⚠️ PAS DE GARDE SUR UNE PILE VIDE, ET C'EST DÉCLARÉ : le seul appelant de
  // production sera resume_after_script() (tâche 9), qui est appelé sur TOUS
  // les chemins de sortie du script, en face d'un push unique. Un pop sans
  // push serait un défaut de HtmlParser, pas une entrée à valider ici -- et
  // une garde muette le cacherait. `empty()` reste testé parce que le
  // vector le fait déjà (le back() d'une pile vide est UB, pas un crash).
  if (!insertion_points_.empty()) insertion_points_.pop_back();
}

bool InputStream::has_insertion_point() const { return !insertion_points_.empty(); }

void InputStream::close() { closed_ = true; }
bool InputStream::closed() const { return closed_; }

int InputStream::next() {
  if (pos_ >= buf_.size()) return -1;
  const int c = static_cast<unsigned char>(buf_[pos_++]);
  compact();
  return c;
}

int InputStream::peek(size_t k) const {
  return pos_ + k < buf_.size() ? static_cast<unsigned char>(buf_[pos_ + k]) : -1;
}

void InputStream::unconsume(size_t n) { pos_ -= std::min(n, pos_); }

size_t InputStream::pos() const { return base_ + pos_; }

void InputStream::compact() {
  if (pos_ <= compact_at_ || pos_ <= kUnconsumeMargin) return;
  const size_t drop = pos_ - kUnconsumeMargin;
  buf_.erase(0, drop);
  pos_ -= drop;                                       // (1)
  base_ += drop;                                      // (2)
  for (size_t& ip : insertion_points_) ip -= drop;    // (3)  ip >= pos_ > drop
  ++compactions_;
}
```

**3c — `src/web/html/parser.hpp` / `.cpp` : la porte de `document.write()`**

```cpp
// src/web/html/parser.hpp -- ajouts
  // LA PORTE DE document.write(), branchée sur DomHost::set_write_hook().
  // ⚠️ ORPHELINE DÉCLARÉE (§15.1, n° 2). SON FUTUR APPELANT DE PRODUCTION :
  // `DomHost::call_method(root, "write", …)` -> le crochet posé par
  // `HtmlPage`, au **J3**. INDIFFÉRABLE parce qu'elle porte le retour
  // TERNAIRE (`NoInsertionPoint` = `document.open()` implicite), impossible à
  // rétablir après coup sans toucher chaque liaison écrite d'ici là.
  // ⚠️ RETIRER CE PARAGRAPHE le jour où `web/bind` l'appelle.
  //
  // ⚠️ ELLE REFUSE PENDANT `pump()`. `in_pump_` n'est pas de la prudence : la
  // thèse du jalon est que pump() n'est JAMAIS réentrée (§4.5), et un
  // document.write venu de l'intérieur serait la seule façon de la violer.
  [[nodiscard]] dom::WriteOutcome document_write(std::string_view utf8);

  [[nodiscard]] bool has_insertion_point() const { return in_.has_insertion_point(); }
```

```cpp
// src/web/html/parser.cpp
dom::WriteOutcome HtmlParser::document_write(std::string_view utf8) {
  if (in_pump_) return dom::WriteOutcome::NoInsertionPoint;
  return in_.write_at_insertion_point(utf8);
}
```

- [ ] **Étape 4 : les relancer et constater le succès**

```bash
cmake --build build-release -j"$(nproc)" \
  && ./build-release/termos_tests web_html_ \
  && ./build-release/termos_tests web_
cmake --build build-debug -j"$(nproc)" && ./build-debug/termos_tests web_html_
python3 tools/couches.py --strict
python3 tools/atteignabilite.py            # tâche 0 : les orphelines n° 1 et 2 doivent
                                           # ressortir NOMMÉES, pas disparaître
```

⚠️ **Les gardes de cette tâche, et comment chacune est discriminée** — vérifiées en **retirant
réellement la ligne**, dix à vingt fois chacune (une exécution unique ne distingue pas
« discriminant » de « discriminant une fois sur deux ») :

| Ligne retirée | Le cas qui tombe |
|---|---|
| `pos_ -= drop;` | `web_html_input_stream_compaction_rebases_the_cursor` (le flux saute des octets), et O1 sous `compact_at = 64` |
| `base_ += drop;` | `web_html_input_stream_compaction_rebases_the_document_offset`, et O3 sur toutes les formes compactées |
| `for (…) ip -= drop;` | `web_html_input_stream_compaction_rebases_a_live_insertion_point`, et `web_html_oracle_o2_an_insertion_survives_a_compaction` |
| `if (ip >= at) ip += utf8.size();` | `web_html_oracle_o2_two_writes_come_out_in_order` : sortie « grasZ<b> » au lieu de « <b>grasZ » |
| `if (at < buf_.size()) ++midbuffer_;` | Aucun cas ne tombe — c'est une **statistique**, pas une garde ; c'est `CHECK(mid_total > 0)` qui la rend obligatoire, et c'est ce compteur-là qui rend l'oracle O2 non complaisant |
| `if (written_ + … > kMaxWrittenBytes)` | `web_html_input_stream_a_write_beyond_the_quota_is_refused` |
| `if (closed_) return;` dans `append()` | `web_html_input_stream_append_after_close_is_ignored_but_a_write_is_not` |
| `if (in_pump_) return …` dans `document_write()` | **AUCUN, et c'est déclaré** : la branche `RunScript` n'a pas de producteur avant la tâche 9, donc rien ne peut appeler `document_write()` depuis l'intérieur de `pump()` au J2. La garde est écrite parce qu'elle est le seul point où la thèse « pump() n'est jamais réentrée » est **exécutable** ; son cas discriminant est `web_html_parser_refuses_to_pump_while_suspended` (tâche 9) |

⚠️ **Ce que ces oracles ne prouvent PAS, écrit là où ils vivent.** À la tâche 4, le point
d'insertion est poussé par **le harnais**, pas par `HtmlParser` : il n'existe encore aucun
`<script>`, donc aucun `AwaitingScript`, donc aucun appelant de production. O2 y prouve la
propriété du **flux**, pas celle du **pilote**. **La tâche 9 rebranche exactement le même
oracle sur la vraie suspension**, et c'est seulement là que la couture est exercée de bout en
bout. Ne pas lire le vert d'aujourd'hui comme une preuve d'appelant — c'est le défaut n° 10 du
§9 bis de `REPRISE.md`.

- [ ] **Étape 5 : campagne de mutation, puis commiter**

```bash
cp tools/mutation.py /var/tmp/camp_t4.py
# FILES = ["src/web/html/input_stream.cpp", "src/web/html/parser.cpp"]
# FILTERS = ["web_html_input_stream_", "web_html_oracle_", "web_html_parser_"]
DRY=1 python3 /var/tmp/camp_t4.py
python3 -u /var/tmp/camp_t4.py > /var/tmp/camp_t4.log
```

Chaque survivante devient un cas, ou une **équivalence déclarée sur place**. ⚠️ Une mutation qui
retire le seul usage d'un paramètre ne compile pas sous `-Werror` : c'est une mutation
**invalide**, pas une survivante.

```bash
git add src/web/html/input_stream.hpp src/web/html/input_stream.cpp \
        src/web/html/parser.hpp src/web/html/parser.cpp \
        tests/html_oracles.hpp tests/test_web_html_oracles.cpp tests/test_web_html.cpp \
  && git commit -m "feat(web/html): le point d'insertion en pile, la compaction a trois rebasages, et les oracles O1 O2 O3"
```

---

## Tâche 5 : le tokeniseur complet — 77 états, 2 231 entités, cinq modes de contenu, et `kFeedSlice` MESURÉ

**Ce qui atterrit dans un filet déjà tendu.** Les trois oracles de la tâche 4 tournent déjà, à
vide, sur un corpus que le tokeniseur réduit sait traiter. Cette tâche fait **deux** choses : elle
écrit soixante-treize états de plus, et elle **élargit `oracles::corpus()`** dans le même
fichier — commentaires, DOCTYPE, RAWTEXT, `<script>` échappé, références de caractères. Chaque
forme neuve du corpus est immédiatement passée aux trois oracles sous les cinq calendriers
(un bloc / N tranches / un octet par tranche / interruption armée / compaction abaissée).

⚠️ **`kFeedSlice` est une valeur À MESURER, pas à choisir.** La spec la fixe provisoirement à
**512** et la déclare **non mesurée** (§18, question ouverte n° 1). Cette tâche exécute le
protocole, écrit le tableau dans le rapport de tâche **et dans le commentaire de la constante**,
puis pose la valeur que le tableau désigne. Si la mesure désigne 512, elle la **désigne** — elle
ne la « confirme » pas d'avance.

**Fichiers :**
- Modifier : `src/web/html/tokenizer.hpp` (les 77 états, les cinq `ContentMode`, la règle
  d'étendue d'une référence résolue), `src/web/html/tokenizer.cpp` (la machine)
- Créer : `src/web/html/entities.hpp` (**généré**, jamais écrit à la main)
- Modifier : `tools/vecteurs.py` (le mode `--entites`, hors ligne, une fois)
- Modifier : `src/web/engine/html_page.hpp` (`kFeedSlice` reçoit sa valeur **mesurée** et son tableau)
- Créer : `tests/test_web_html_fuzz.cpp`, `tests/test_web_html_bench.cpp`
- Test : `tests/test_web_html.cpp`, `tests/html_oracles.hpp` (le corpus s'élargit)

**Interfaces :**

- **Consomme** (tâches 2 et 4, sauf mention) :

```cpp
// src/web/html/input_stream.hpp                   -- tâches 2 et 4
[[nodiscard]] int next();                     // consomme un octet, -1 si épuisé
[[nodiscard]] int peek(size_t k = 0) const;   // -1 NE VEUT PAS DIRE « fin »
void unconsume(size_t n = 1);
[[nodiscard]] size_t pos() const;             // décalage DOCUMENT du prochain octet
[[nodiscard]] bool closed() const;
void set_compact_at_for_tests(size_t bytes);
[[nodiscard]] size_t midbuffer_insertions_for_tests() const;

// src/web/text/encoding.hpp                       -- tâche 3
[[nodiscard]] char32_t windows1252_high(uint8_t byte);

// src/web/engine/interrupt.hpp                    -- J1
void poll();  [[nodiscard]] bool stopped() const;  static constexpr size_t kPollInterval = 256;

// src/web/html/tokenizer.hpp    -- tâche 2 : QUATRE jetons (StartTag, EndTag,
//   Character, Eof), `Yield`, `Token`. DoctypeToken et CommentToken sont
//   PRODUITS PAR CETTE TÂCHE, avec leurs sept transitions de récupération.
// src/web/dom/document.hpp                        -- tâche 2
[[nodiscard]] size_t node_count_for_tests() const;
static constexpr size_t kMaxNodes = 1u << 20;
// tests/html_oracles.hpp                          -- tâche 4
namespace oracles { struct FeedPlan; struct Run; Run drive(std::string_view, const FeedPlan&);
                    std::string same_stream(const Run&, const Run&, bool);
                    std::string check_partition(const Run&);
                    const std::vector<std::string>& corpus(); }
```

- **Produit** (les tâches 6, 8, 9 et 12 en dépendent) :

```cpp
// src/web/html/tokenizer.hpp
// LES DEUX JETONS QUI MANQUAIENT, et le variant passe de QUATRE à SIX.
// ⚠️ AJOUTER UNE ALTERNATIVE FAIT ÉCHOUER LA COMPILATION DE CHAQUE std::visit
// EXHAUSTIF DÉJÀ ÉCRIT -- c'est le garde du compilateur sur un variant, et
// c'est le mécanisme, pas un effet de bord. Deux sites le subissent et doivent
// être complétés dans le même commit : `TreeBuilder::accept()` (tâche 6, qui
// écrit `on(const DoctypeToken&)` et `on(const CommentToken&)`) et
// `oracles::flatten()` (tests/html_oracles.hpp, deux branches, étape 1a bis).
struct DoctypeToken { std::string name, public_id, system_id;
                      bool has_name = false, has_public_id = false, has_system_id = false;
                      bool force_quirks = false; size_t offset = 0, end = 0; };
struct CommentToken { std::string data; size_t offset = 0, end = 0; };
using Token = std::variant<DoctypeToken, StartTagToken, EndTagToken,
                           CommentToken, CharacterToken, EofToken>;
enum class TokState : uint8_t { /* les 77, listés à l'étape 3a */ };
enum class ContentMode : uint8_t { Data, Rcdata, Rawtext, ScriptData, Plaintext };
void set_content_mode(ContentMode m, std::string_view appropriate_end_tag);
[[nodiscard]] TokState state_for_tests() const;

// src/web/html/entities.hpp
namespace sshos::web::html::entities {
struct Entry { std::string_view name; char32_t a; char32_t b; };
inline constexpr size_t kCount = 2231;
inline constexpr size_t kMaxNameBytes = 32;
inline constexpr std::array<Entry, kCount> kTable = {{ /* généré */ }};
[[nodiscard]] const Entry* find(std::string_view name);
[[nodiscard]] bool has_prefix(std::string_view p);
}

// src/web/engine/html_page.hpp
static constexpr size_t kFeedSlice = /* la valeur que la mesure désigne */;
```

- [ ] **Étape 1 : écrire les tests qui échouent**

**1a bis — les deux branches neuves de `oracles::flatten()`**

Le variant gagne `DoctypeToken` et `CommentToken` ; `flatten()` ne compile plus tant qu'il ne
les nomme pas. Deux branches, à insérer **en tête** de la chaîne (l'ordre suit celui du
variant, pour que le fichier se relise contre `tokenizer.hpp`) :

```cpp
// tests/html_oracles.hpp -- dans flatten(), avant la branche StartTagToken.
  if (const auto* d = std::get_if<h::DoctypeToken>(&t)) {
    f.kind = Kind::Doctype;
    f.name = d->name; f.public_id = d->public_id; f.system_id = d->system_id;
    f.force_quirks = d->force_quirks; f.offset = d->offset; f.end = d->end;
  } else if (const auto* c = std::get_if<h::CommentToken>(&t)) {
    f.kind = Kind::Comment;
    f.data = c->data; f.offset = c->offset; f.end = c->end;
  } else if (const auto* s = std::get_if<h::StartTagToken>(&t)) {
    // … la suite, inchangée depuis la tâche 4 …
```

⚠️ **Les quatre champs `data`, `public_id`, `system_id` et `force_quirks` existent déjà dans
`Flat` depuis la tâche 4**, inertes : `same_value()` les comparait sur des chaînes vides. Ils
deviennent vivants ici sans qu'une seule ligne de `same_value()` ni des sept cas d'oracle ne
bouge — c'est tout l'intérêt de les avoir posés d'avance.

**1a — élargir le corpus des trois oracles (le filet d'abord)**

```cpp
// tests/html_oracles.hpp -- corpus() gagne ses formes neuves. AUCUN AUTRE
// FICHIER N'EST TOUCHÉ : les sept cas d'oracle de la tâche 4 balaient
// automatiquement ce que l'on ajoute ici, sous les cinq calendriers.
inline const std::vector<std::string>& corpus() {
  static const std::vector<std::string> c = {
      "", "a", "<p>a</p>",
      "<p class=\"x y\" id=z>bonjour</p><p>deux</p>",
      "<div a=1 b='2' c>texte avec des espaces</div>",
      "<p>" + std::string(4096, 'x') + "</p>",
      "<a href=/suite>lien</a> et du texte apres",
      "<p><p><p>trois ouvertures sans fermeture",
      "</p>fermante orpheline", "<img/><br />",
      // ---- ce que la tâche 5 ajoute ----
      "<!DOCTYPE html><p>a</p>",
      "<!DOCTYPE html PUBLIC \"-//W3C//DTD HTML 4.01//EN\" \"http://x/y.dtd\">",
      "<!doctype>", "<!DOCTYPE html SYSTEM 'x'>",
      "<!-- un commentaire -->texte<!--->", "<!-->", "<!--<!-->", "<!--a--!>b",
      "<? bogus comment ?>", "</>", "</ >",
      "<style>a { x: '</styl' }</style>fin",
      "<title>&amp; dans du RCDATA</title>",
      "<script>var a = 1 < 2;</script>",
      "<script><!-- <script> imbrique </script> --></script>",
      "<script>a</scr" "ipt>b</script>",
      "<plaintext>tout <ce> qui suit est du texte",
      "&amp; &amp &notit; &not &lang &lang; &#65; &#x41; &#128; &#xD800; &#0; &unknown;",
      "<p a=\"&amp;\" b='&notit;' c=&amp>x</p>",
      "<textarea></textarea >",
      "<p>" + std::string(200, '&') + "</p>",
      "<!--" + std::string(4096, '-') + "-->",
      "<a " + std::string(300, 'b') + "=" + std::string(300, 'c') + ">",
  };
  return c;
}
```

**1b — les cas du tokeniseur**

```cpp
// tests/test_web_html.cpp -- ajouts
namespace {
// Tokenise en un bloc et rend le flux aplati : le même pilote qu'oracles::drive
// avec un plan vide, mais nommé ici pour que les cas se lisent.
std::vector<oracles::Flat> jetons(std::string_view doc) {
  return oracles::drive(doc, {}).tokens;
}
// Le texte des CharacterToken, concaténé en UTF-8.
// ⚠️ `sshos::encode_utf8()` (common/utf8.hpp), JAMAIS `th::show()`. Le `show()`
// du harnais est une représentation de DÉBOGAGE : il rend « U'A' » pour un
// ASCII imprimable et « U+00AC » sinon (tests/harness.hpp:107-120). Avec lui,
// `texte("&#65;")` rendrait la chaîne de six caractères « U'A' » et AUCUNE des
// quatorze assertions d'entités de cette étape ne pourrait passer, ni
// maintenant ni jamais. `encode_utf8()` est déjà dans le bloc Consomme de la
// tâche 2 ; le fichier gagne `#include "common/utf8.hpp"`.
std::string texte(std::string_view doc) {
  std::string s;
  for (const oracles::Flat& f : jetons(doc)) {
    if (f.kind == oracles::Kind::Character) s += sshos::encode_utf8(f.ch);
  }
  return s;
}
}  // namespace

TEST(web_html_tokenizer_has_seventy_seven_states) {
  // ⚠️ QUATRE-VINGTS DANS LA NORME, SOIXANTE-DIX-SEPT ICI. CdataSection,
  // CdataSectionBracket et CdataSectionEnd sont COUPÉS (décision 6) : la norme
  // n'y entre QUE si le nœud courant ajusté est dans un espace de noms
  // étranger, condition INATTEIGNABLE sans SVG ni MathML. Ce compte est le
  // seul endroit du dépôt où « WHATWG complet SAUF ces trois-là » est
  // exécutable ; sans lui, en ajouter un quatrième par erreur ne se verrait
  // nulle part.
  CHECK(static_cast<size_t>(html::TokState::NumericCharacterReferenceEnd) + 1 == size_t{77});
}

TEST(web_html_tokenizer_a_markup_declaration_split_by_a_slice_waits_for_more) {
  // LE DÉFAUT CLASSIQUE D'UN TOKENISEUR REPRENABLE : une comparaison
  // multi-octets qui ne lit pas closed(). Invisible si le corps arrivait d'un
  // bloc -- et c'est pourquoi kFeedSlice existe.
  oracles::FeedPlan un;
  un.slices = {3};   // « <!- » puis « -co » puis…
  const oracles::Run a = oracles::drive("<!--commentaire-->apres", un);
  CHECK(!a.stuck);
  CHECK_EQ(oracles::same_stream(oracles::drive("<!--commentaire-->apres", {}), a, true),
           std::string());
  const std::vector<oracles::Flat> t = jetons("<!--commentaire-->apres");
  REQUIRE(t.size() >= 1);
  CHECK(t[0].kind == oracles::Kind::Comment);
  CHECK_EQ(t[0].data, std::string("commentaire"));
  CHECK_EQ(t[0].offset, size_t{0});
  CHECK_EQ(t[0].end, size_t{18});
}

TEST(web_html_tokenizer_an_end_tag_split_by_a_slice_still_closes_rawtext) {
  // « </scr » + « ipt> » à cheval sur deux tranches. Le seul état qui le tient
  // est ScriptDataEndTagName, avec son « temporary buffer » en MEMBRE.
  const std::string doc = "<script>a</script>b";
  oracles::FeedPlan coupe;
  coupe.slices = {13, 2, 2, 2};
  const oracles::Run a = oracles::drive(doc, coupe);
  CHECK(!a.stuck);
  CHECK_EQ(oracles::same_stream(oracles::drive(doc, {}), a, true), std::string());
}

TEST(web_html_tokenizer_rawtext_keeps_a_foreign_tag_as_text) {
  // set_content_mode() est POSÉ PAR LE CONSTRUCTEUR D'ARBRE, jamais deviné ici.
  // Ce cas le pose à la main : le tokeniseur ne connaît pas la liste des
  // éléments concernés, et c'est ce qui rend les deux modules séparables.
  html::InputStream in;
  in.append("x</styl>y</style>z");
  in.close();
  html::Tokenizer tok(in);
  tok.set_content_mode(html::ContentMode::Rawtext, "style");
  Interrupt intr;
  std::string txt;
  std::string fermante;
  for (;;) {
    html::Token t;
    const html::Yield y = tok.next(t, intr);
    if (y != html::Yield::Token) break;
    if (const auto* c = std::get_if<html::CharacterToken>(&t)) {
      txt += static_cast<char>(c->ch);
    } else if (const auto* e = std::get_if<html::EndTagToken>(&t)) {
      fermante = e->name;
    }
  }
  CHECK_EQ(txt, std::string("x</styl>y"));   // la fausse fermante reste du TEXTE
  CHECK_EQ(fermante, std::string("style"));
}

TEST(web_html_tokenizer_script_data_survives_a_nested_script_tag) {
  // Les six états « double escaped » existent pour cette seule forme, et elle
  // est RÉELLE : c'est le motif de tous les scripts qui écrivent du HTML.
  const std::string doc = "<script><!--<script>x</script>--></script>fin";
  const std::vector<oracles::Flat> t = jetons(doc);
  size_t fermantes_script = 0;
  for (const oracles::Flat& f : t) {
    if (f.kind == oracles::Kind::EndTag && f.name == "script") ++fermantes_script;
  }
  CHECK_EQ(fermantes_script, size_t{1});   // UNE seule, la seconde
  CHECK_EQ(oracles::check_partition(oracles::drive(doc, {})), std::string());
}

TEST(web_html_tokenizer_plaintext_never_leaves_its_state) {
  html::InputStream in;
  in.append("<b>tout ceci</b> est du texte");
  in.close();
  html::Tokenizer tok(in);
  tok.set_content_mode(html::ContentMode::Plaintext, "");
  Interrupt intr;
  std::string txt;
  for (;;) {
    html::Token t;
    if (tok.next(t, intr) != html::Yield::Token) break;
    if (const auto* c = std::get_if<html::CharacterToken>(&t)) txt += static_cast<char>(c->ch);
  }
  CHECK_EQ(txt, std::string("<b>tout ceci</b> est du texte"));
  CHECK(tok.state_for_tests() == html::TokState::Plaintext);
}

TEST(web_html_tokenizer_state_for_tests_names_where_it_stopped) {
  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR. Un `state()`
  // nu aurait échappé aux DEUX passages de balayage.py, comme
  // vt::Parser::state() y échappe aujourd'hui. Ce cas est le lecteur qui
  // justifie le suffixe.
  html::InputStream in;
  in.append("<div ");   // PAS de close() : le flux n'est pas fini
  html::Tokenizer tok(in);
  Interrupt intr;
  html::Token t;
  CHECK(tok.next(t, intr) == html::Yield::NeedInput);
  CHECK(tok.state_for_tests() == html::TokState::BeforeAttributeName);
}

TEST(web_html_entities_the_table_is_complete_and_sorted) {
  // ⚠️ LE COMPTE EN DUR EST LA GARDE : un entities.json tronqué, ou une page
  // d'erreur renommée .json, produirait une table courte et le tokeniseur
  // passerait au vert en résolvant MOINS d'entités.
  CHECK_EQ(html::entities::kTable.size(), size_t{2231});
  CHECK_EQ(html::entities::kCount, size_t{2231});
  bool trie = true;
  size_t plus_long = 0;
  for (size_t i = 0; i < html::entities::kTable.size(); ++i) {
    plus_long = std::max(plus_long, html::entities::kTable[i].name.size());
    if (i > 0 && !(html::entities::kTable[i - 1].name < html::entities::kTable[i].name)) {
      trie = false;
    }
  }
  CHECK(trie);   // sans le tri, la dichotomie rend n'importe quoi, en silence
  CHECK_EQ(plus_long, html::entities::kMaxNameBytes);
  const auto* amp = html::entities::find("amp;");
  REQUIRE(amp != nullptr);
  CHECK_EQ(amp->a, U'&');
  CHECK(html::entities::find("pasuneentite;") == nullptr);
  CHECK(html::entities::has_prefix("Counter"));
  CHECK(!html::entities::has_prefix("zzzz"));
}

TEST(web_html_entities_the_longest_prefix_wins_and_notit_is_the_trap) {
  // `&notit;` rend « ¬it; » -- la référence `&not` SANS point-virgule gagne, et
  // c'est la norme. Un tokeniseur qui exige le point-virgule casse des pages
  // réelles ; un tokeniseur qui l'ignore casse `&lang;` vs `&lang`. LES DEUX.
  CHECK_EQ(texte("&notit;"), std::string("¬it;"));
  CHECK_EQ(texte("&not"), std::string("¬"));
  CHECK_EQ(texte("&amp;x"), std::string("&x"));
  CHECK_EQ(texte("&amp x"), std::string("& x"));
  CHECK_EQ(texte("&lang;"), std::string("⟨"));
  CHECK_EQ(texte("&lang"), std::string("&lang"));   // pas d'entité `lang` sans `;`
  CHECK_EQ(texte("&unknown;"), std::string("&unknown;"));
}

TEST(web_html_entities_in_an_attribute_follow_the_attribute_rule) {
  // DANS UN ATTRIBUT, une référence sans point-virgule suivie de `=` ou d'un
  // alphanumérique n'est PAS résolue : c'est la seule différence de la norme
  // entre le texte et les attributs, et elle existe pour les URL héritées.
  const std::vector<oracles::Flat> t = jetons("<p a=\"&amp;\" b='&notit;' c=x&amp=y>");
  REQUIRE(t.size() >= 1);
  REQUIRE_EQ(t[0].attrs.size(), size_t{3});
  CHECK_EQ(t[0].attrs[0].second, std::string("&"));
  CHECK_EQ(t[0].attrs[1].second, std::string("¬it;"));
  CHECK_EQ(t[0].attrs[2].second, std::string("x&amp=y"));
}

TEST(web_html_tokenizer_numeric_references_take_their_five_fixups) {
  CHECK_EQ(texte("&#65;"), std::string("A"));
  CHECK_EQ(texte("&#x41;"), std::string("A"));
  // ⚠️ LA PLAGE C1 PASSE PAR LA TABLE windows-1252, ET C'EST LA NORME : la
  // MÊME table que celle de web/text, appelée et non recopiée.
  CHECK_EQ(texte("&#128;"), std::string("€"));
  CHECK_EQ(texte("&#0;"), std::string("�"));
  CHECK_EQ(texte("&#xD800;"), std::string("�"));
  CHECK_EQ(texte("&#x110000;"), std::string("�"));
}

TEST(web_html_tokenizer_a_doctype_records_what_the_quirks_mode_will_read) {
  // ⚠️ public_id / system_id / force_quirks SONT DES ORPHELINES DÉCLARÉES
  // (§15.1, n° 11) : leur lecteur est le mode quirks de la cascade, au J4. Ils
  // sont posés MAINTENANT parce qu'ils sont le RÉSULTAT de sept transitions du
  // tokeniseur -- ne pas les poser, c'est ne pas écrire ces sept transitions,
  // et rien ne les redemandera au J4. Ils sont VÉRIFIÉS sans être lus.
  const std::vector<oracles::Flat> t =
      jetons("<!DOCTYPE html PUBLIC \"-//W3C//DTD HTML 4.01//EN\" \"http://x/y.dtd\">");
  REQUIRE(t.size() >= 1);
  CHECK(t[0].kind == oracles::Kind::Doctype);
  CHECK_EQ(t[0].name, std::string("html"));
  CHECK_EQ(t[0].public_id, std::string("-//W3C//DTD HTML 4.01//EN"));
  CHECK_EQ(t[0].system_id, std::string("http://x/y.dtd"));
  CHECK(!t[0].force_quirks);
  const std::vector<oracles::Flat> b = jetons("<!DOCTYPE>");
  REQUIRE(b.size() >= 1);
  CHECK(b[0].force_quirks);   // un DOCTYPE sans nom force le mode quirks
}

TEST(web_html_tokenizer_a_duplicate_attribute_keeps_the_first) {
  // La règle WHATWG, et c'est elle qui rend l'ORDRE des attributs observable :
  // c'est aussi pourquoi Slot::attrs est un vector et pas une map.
  const std::vector<oracles::Flat> t = jetons("<p id=un id=deux class=c>");
  REQUIRE(t.size() >= 1);
  REQUIRE_EQ(t[0].attrs.size(), size_t{2});
  CHECK_EQ(t[0].attrs[0].first, std::string("id"));
  CHECK_EQ(t[0].attrs[0].second, std::string("un"));
  CHECK_EQ(t[0].attrs[1].first, std::string("class"));
}

TEST(web_html_tokenizer_polls_interrupt_once_per_consumed_byte) {
  // ⚠️ UNE FOIS PAR OCTET CONSOMMÉ, PAS UNE FOIS PAR JETON ÉMIS. Trois familles
  // d'états peuvent avaler 8 Mio SANS produire un seul jeton
  // (RAWTEXT/ScriptData, Comment, BogusComment) ; un poll() par jeton ne les
  // couvrirait pas du tout. Le cas ci-dessous EST une de ces trois familles.
  html::InputStream in;
  in.append("<!--" + std::string(100000, 'x') + "-->");
  in.close();
  html::Tokenizer tok(in);
  size_t consultations = 0;
  Interrupt intr([&] { ++consultations; return false; });
  for (;;) {
    html::Token t;
    if (tok.next(t, intr) == html::Yield::Done) break;
  }
  // 100 008 octets / kPollInterval = ~390 consultations. La borne basse suffit :
  // c'est l'ordre de grandeur qui distingue « par octet » de « par jeton »
  // (lequel en donnerait DEUX pour ce document).
  CHECK(consultations > 100u);
}

TEST(web_html_tokenizer_an_interruption_leaves_the_state_resumable) {
  const std::string doc = "<!--" + std::string(5000, 'y') + "--><p>a</p>";
  oracles::FeedPlan hache;
  hache.interrupt_always = true;
  const oracles::Run a = oracles::drive(doc, hache);
  CHECK(a.interruptions > 0);
  CHECK_EQ(oracles::same_stream(oracles::drive(doc, {}), a, true), std::string());
}
```

**1c — le fuzz**

```cpp
// tests/test_web_html_fuzz.cpp
#include <cstdlib>
#include <string>
#include <vector>

#include "harness.hpp"
#include "html_oracles.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/html/parser.hpp"

namespace {

size_t iterations() {
  // TERMOS_FUZZ_ITERS=1000000 à la demande ; borné dans la suite normale, qui
  // doit rester une suite.
  if (const char* e = ::getenv("TERMOS_FUZZ_ITERS")) {
    const long n = std::strtol(e, nullptr, 10);
    if (n > 0) return static_cast<size_t>(n);
  }
  return 2000;
}

// MUTATEUR CONSCIENT DE LA STRUCTURE : des octets aléatoires n'atteindraient
// jamais ScriptDataDoubleEscapeEnd ni BetweenDoctypePublicAndSystemIdentifiers.
const char* const kFragments[] = {
    "<p>", "</p>", "<div a=1>", "<a href='x'>", "</a>", "texte ", "<!-- c -->",
    "<!DOCTYPE html>", "<!DOCTYPE html PUBLIC 'a' \"b\">", "<script>", "</script>",
    "<style>", "</style>", "<title>", "</title>", "<plaintext>", "<textarea>",
    "&amp;", "&notit;", "&#128;", "&#xD800;", "&", "&#", "&#x",
    "<!--", "-->", "--!>", "<!", "</", "<", ">", "=", "\"", "'", "/", "\t", "\n",
    "<script><!--<script>", "</scr", "ipt>", "<!DOCTYPE html SYSTEM 'x'>",
};

std::string forger(oracles::Rng& rng) {
  std::string s;
  const uint32_t n = 1 + rng.below(24);
  for (uint32_t i = 0; i < n; ++i) {
    s += kFragments[rng.below(sizeof(kFragments) / sizeof(kFragments[0]))];
    if (rng.below(8) == 0) s += static_cast<char>(0x20 + rng.below(0x5F));
  }
  return s;
}

}  // namespace

TEST(web_html_fuzz_the_oracles_hold_on_every_drawn_input) {
  oracles::Rng rng{0x9E3779B97F4A7C15ULL};
  size_t mid_total = 0;
  for (size_t it = 0; it < iterations(); ++it) {
    const uint64_t graine = rng.s;   // UN ÉCHEC SE REJOUE DEPUIS SA SEULE GRAINE
    const std::string doc = forger(rng);

    const oracles::Run ref = oracles::drive(doc, {});
    if (ref.stuck) {
      th::fail(__FILE__, __LINE__, "NeedInput sur un flux clos, graine 0x" +
                                       std::to_string(graine) + " : " + doc);
      continue;
    }
    // O1 : le même flux quel que soit le calendrier.
    oracles::FeedPlan un_octet; un_octet.slices = {1};
    oracles::FeedPlan hache; hache.slices = {5, 1, 3}; hache.interrupt_always = true;
    hache.compact_at = 64;
    for (const oracles::FeedPlan& p : {un_octet, hache}) {
      const oracles::Run r = oracles::drive(doc, p);
      const std::string d = oracles::same_stream(ref, r, true);
      if (!d.empty()) {
        th::fail(__FILE__, __LINE__,
                 "O1, graine 0x" + std::to_string(graine) + " : " + d + "\n       doc = " + doc);
      }
    }
    // O3 : la partition, sur CHAQUE entrée tirée.
    if (!doc.empty()) {
      const std::string d = oracles::check_partition(ref);
      if (!d.empty()) {
        th::fail(__FILE__, __LINE__,
                 "O3, graine 0x" + std::to_string(graine) + " : " + d + "\n       doc = " + doc);
      }
    }
    // O2 : une insertion NON VIDE, à une position tirée.
    if (doc.size() > 2) {
      oracles::FeedPlan ecrit;
      ecrit.write = "<b>i</b>";
      ecrit.write_at = rng.below(static_cast<uint32_t>(doc.size()));
      ecrit.compact_at = 64;
      const oracles::Run r = oracles::drive(doc, ecrit);
      mid_total += r.midbuffer_insertions;
      const std::string concat =
          doc.substr(0, r.inserted_at) + ecrit.write + doc.substr(r.inserted_at);
      const std::string d = oracles::same_stream(oracles::drive(concat, {}), r, true);
      if (!d.empty()) {
        th::fail(__FILE__, __LINE__,
                 "O2, graine 0x" + std::to_string(graine) + " : " + d + "\n       doc = " + doc);
      }
    }
  }
  // ⚠️ LA PARADE MÉCANIQUE DU §16.1, RAPPORTÉE ET ASSERTÉE. UN LOT OÙ CE
  // COMPTEUR RESTE À ZÉRO ÉCHOUE : il voudrait dire que toutes les insertions
  // sont tombées à buf_.size(), c'est-à-dire des `append` nus, et que l'oracle
  // O2 n'a jamais exercé un seul memmove de queue ni un seul rebasage.
  std::fprintf(stderr, "  [O2/fuzz] insertions a `at < buf_.size()` : %zu sur %zu tirages\n",
               mid_total, iterations());
  CHECK(mid_total > 0);
}

TEST(web_html_fuzz_the_tree_stays_under_the_node_ceiling) {
  oracles::Rng rng{0xD1B54A32D192ED03ULL};
  for (size_t it = 0; it < iterations(); ++it) {
    const std::string doc = forger(rng);
    sshos::web::dom::Document d;
    sshos::web::dom::Mutation mut(d);
    sshos::web::html::HtmlParser p(mut, d.root());
    sshos::web::Interrupt in;
    p.append(doc);
    p.close();
    // ⚠️ TROIS ISSUES SEULEMENT À CETTE TÂCHE : `Done`, `NeedInput`,
    // `Interrupted`. `ParseStatus::AwaitingScript` n'existe pas encore -- il
    // naît à la tâche 9 avec `Action::RunScript`, et l'écrire ici serait une
    // erreur de compilation, pas une branche morte. Le document est alimenté
    // en entier PUIS clos, donc `NeedInput` ne peut plus revenir et
    // l'Interrupt est libre : la seule issue possible est `Done`.
    CHECK(p.pump(in) == sshos::web::html::ParseStatus::Done);
    CHECK(d.node_count_for_tests() <= sshos::web::dom::Document::kMaxNodes);
  }
}
```

**1d — la mesure de `kFeedSlice`**

```cpp
// tests/test_web_html_bench.cpp
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/html_page.hpp"
#include "web/html/parser.hpp"
#include "web/text/decoder.hpp"

using namespace sshos::web;

namespace {

struct Mesure { double total_ms = 0.0; double pire_intervalle_ms = 0.0; };

// LA BOUCLE DE §7.6, ISOLÉE DE LA PEINTURE. kFeedSlice borne une FRONTIÈRE DE
// REPRISE de l'ANALYSE : y mêler ReadingModeBuilder::rebuild() mesurerait deux
// grandeurs à la fois -- l'erreur exacte que mesure_bande_passante.py a déjà
// commise une fois (« 7 649 o / 3 600 cellules », deux grandeurs différentes).
Mesure une_passe(const std::string& src, size_t tranche) {
  using horloge = std::chrono::steady_clock;
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  text::Decoder dec(text::Encoding::Utf8);
  horloge::time_point precedent = horloge::now();
  double pire = 0.0;
  // LA SOURCE EST CONSULTÉE UN PASSAGE SUR kPollInterval (256) : l'écart entre
  // deux appels de cette lambda EST « le pire intervalle entre deux
  // consultations d'Interrupt », y compris le temps passé hors du tokeniseur
  // (decode, append, Mutation).
  Interrupt in([&]() {
    const horloge::time_point m = horloge::now();
    const double dt = std::chrono::duration<double, std::milli>(m - precedent).count();
    if (dt > pire) pire = dt;
    precedent = m;
    return false;
  });
  const size_t pas = tranche == 0 ? src.size() : tranche;
  size_t fed = 0;
  bool fini = false;
  const horloge::time_point debut = horloge::now();
  // ⚠️ TROIS CAS, PARCE QUE `ParseStatus` EN A TROIS ICI. La tâche 9 en ajoute
  // un quatrième (`AwaitingScript`) et `-Wswitch -Werror` REFUSERA de compiler
  // ce switch tant qu'elle ne l'aura pas complété -- c'est le mécanisme qui
  // garantit qu'elle n'oubliera pas ce fichier. Aucune des quatre formes de
  // document mesurées ne porte de `<script>`, donc la mesure de kFeedSlice ne
  // change pas de sens ce jour-là.
  while (!fini) {
    switch (p.pump(in)) {
      case html::ParseStatus::Done: fini = true; break;
      case html::ParseStatus::Interrupted: fini = true; break;
      case html::ParseStatus::NeedInput:
        if (fed >= src.size()) {
          p.append(dec.finish());
          p.close();
        } else {
          const size_t n = std::min(pas, src.size() - fed);
          p.append(dec.decode(std::string_view(src).substr(fed, n)));
          fed += n;
        }
        break;
    }
  }
  Mesure m;
  m.total_ms = std::chrono::duration<double, std::milli>(horloge::now() - debut).count();
  m.pire_intervalle_ms = pire;
  return m;
}

// LES QUATRE FORMES, ET ELLES NE SONT PAS DÉCORATIVES : chacune stresse une
// famille d'états différente, et le pire intervalle ne vient pas de la même
// dans les quatre.
std::vector<std::pair<const char*, std::string>> formes(size_t cible) {
  std::vector<std::pair<const char*, std::string>> f;
  std::string prose;
  while (prose.size() < cible) prose += "<p>Une ligne de prose accentu&eacute;e, r&eacute;p&eacute;t&eacute;e.</p>\n";
  f.emplace_back("prose + entites", prose);
  f.emplace_back("un seul <style> (RAWTEXT, aucun jeton)",
                 "<style>" + std::string(cible, 'z') + "</style>");
  std::string attributs = "<div";
  while (attributs.size() < cible) attributs += " attribut-assez-long=\"une valeur assez longue\"";
  f.emplace_back("une balise a milliers d'attributs", attributs + ">x</div>");
  f.emplace_back("un seul commentaire (aucun jeton)",
                 "<!--" + std::string(cible, 'c') + "-->");
  return f;
}

}  // namespace

TEST(web_html_feedslice_holds_the_hundred_millisecond_budget) {
  // LE GARDE-FOU PERMANENT, RAPIDE : à la valeur de production, sur la forme
  // la plus défavorable, le pire intervalle entre deux consultations
  // d'Interrupt reste très en dessous des 100 ms du §14.3.
  // ⚠️ C'EST LE SEUL CAS DE CETTE TÂCHE QUI MESURE UNE HORLOGE. Marge
  // généreuse, et S'IL DEVIENT INSTABLE, LE RELANCER AVANT DE CREUSER : la
  // machine compile et fait tourner des conteneurs en parallèle.
  const std::string doc = "<style>" + std::string(256u * 1024u, 'z') + "</style>";
  const Mesure m = une_passe(doc, HtmlPage::kFeedSlice);
  std::fprintf(stderr, "  [kFeedSlice=%zu] total %.1f ms, pire intervalle %.1f ms\n",
               HtmlPage::kFeedSlice, m.total_ms, m.pire_intervalle_ms);
  CHECK(m.pire_intervalle_ms < 100.0);
}

TEST(web_html_feedslice_measurement_protocol) {
  // LE PROTOCOLE DE kMaxFileBytes, TRANSPOSÉ : dix passes, quatre formes,
  // MINIMUM ET MAXIMUM RAPPORTÉS SÉPARÉMENT, plus le pire intervalle entre
  // deux consultations d'Interrupt. Un budget se juge sur le MAXIMUM.
  // ⚠️ IL NE TOURNE QUE SUR DEMANDE : dix passes sur quatre formes de 1 Mio
  // pour six valeurs de tranche est une mesure, pas une suite de tests.
  //   TERMOS_MESURE_FEEDSLICE=1 ./build-release/termos_tests web_html_feedslice_measurement
  if (::getenv("TERMOS_MESURE_FEEDSLICE") == nullptr) {
    std::fprintf(stderr, "  [mesure] non demandee (TERMOS_MESURE_FEEDSLICE=1 pour la lancer)\n");
    return;
  }
  const size_t kPasses = 10;
  const size_t kTranches[] = {128, 256, 512, 1024, 4096, 0 /* un bloc */};
  std::fprintf(stderr,
               "  forme                                     tranche   total ms      "
               "pire intervalle ms\n");
  for (const auto& [nom, doc] : formes(1u << 20)) {
    for (const size_t t : kTranches) {
      double tmin = 1e18, tmax = 0, imin = 1e18, imax = 0;
      for (size_t p = 0; p < kPasses; ++p) {
        const Mesure m = une_passe(doc, t);
        tmin = std::min(tmin, m.total_ms); tmax = std::max(tmax, m.total_ms);
        imin = std::min(imin, m.pire_intervalle_ms);
        imax = std::max(imax, m.pire_intervalle_ms);
      }
      std::fprintf(stderr, "  %-40s %7zu  %6.1f-%6.1f   %6.2f-%6.2f\n", nom,
                   t, tmin, tmax, imin, imax);
    }
  }
  // AUCUNE ASSERTION ICI, ET C'EST VOULU : ce cas MESURE, il ne juge pas. Le
  // jugement est écrit dans le rapport de tâche et dans le commentaire de
  // kFeedSlice, à la main, par qui a lu le tableau.
}
```

- [ ] **Étape 2 : les lancer et constater l'échec**

```bash
cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_
```

Attendu : **ÉCHEC de compilation** — `fatal error: web/html/entities.hpp: Aucun fichier ou
dossier de ce type`, puis
`error: 'NumericCharacterReferenceEnd' is not a member of 'sshos::web::html::TokState'`, puis
`error: 'set_content_mode' … no member`. Une fois l'en-tête et l'énumération posés, à
l'exécution :

```
  FAIL tests/test_web_html.cpp:NN  CHECK_EQ(texte("&notit;"), std::string("¬it;"))
       obtenu = "&notit;"
       attendu = "\xc2\xacit;"
  FAIL tests/test_web_html.cpp:NN  CHECK_EQ(t[0].kind, 3)
       obtenu = 4
       attendu = 3
  FAIL tests/test_web_html_oracles.cpp:NN  CHECK_EQ(oracles::check_partition(r), std::string())
       obtenu = "trou/chevauchement en 3 : #4 [7,8) puis #3 [0,18)"
       attendu = ""
```

- [ ] **Étape 3 : l'implémentation minimale**

**3a — `src/web/html/tokenizer.hpp` : les 77 états, nommés un par un**

```cpp
// LES ÉTATS DE LA SECTION *Tokenization* DE LA NORME, NOMMÉS UN PAR UN, dans un
// MEMBRE `uint8_t` -- JAMAIS une position dans une fonction récursive. C'est
// cette phrase-là qui EST la suspendabilité : tout ce que le tokeniseur sait vit
// dans les membres de cette classe, rien ne vit dans la pile d'appel.
//
// ⚠️ QUATRE-VINGTS DANS LA NORME, SOIXANTE-DIX-SEPT ICI. Les trois états
// CdataSection, CdataSectionBracket et CdataSectionEnd sont COUPÉS (décision 6
// de l'utilisateur). La norme n'y entre QUE si « le nœud courant ajusté est dans
// un espace de noms étranger » : sans SVG ni MathML la condition est
// inatteignable, `<![CDATA[` devient un commentaire bogué -- ce qui est le
// comportement CORRECT -- et aucun fuzzing ne les couvrirait jamais. Ils
// reviennent AVEC le contenu étranger, au J5a. Ce tokeniseur est donc « WHATWG
// complet SAUF ces trois états », et cette phrase doit rester ici : sans elle,
// le fichier laisse croire à une conformité totale.
//
// ⚠️ ET LE CANAL DES ~60 CODES D'ERREUR WHATWG N'EXISTE PAS, délibérément : à la
// fois de la surface morte (aucun jalon ne les lit) et un défaut de ressource
// (un std::vector<ParseError> non borné dans le corps chaud, sur une page
// hostile). C'est aussi ce que « WHATWG complet » veut dire ici.
enum class TokState : uint8_t {
  Data, Rcdata, Rawtext, ScriptData, Plaintext,
  TagOpen, EndTagOpen, TagName,
  RcdataLessThanSign, RcdataEndTagOpen, RcdataEndTagName,
  RawtextLessThanSign, RawtextEndTagOpen, RawtextEndTagName,
  ScriptDataLessThanSign, ScriptDataEndTagOpen, ScriptDataEndTagName,
  ScriptDataEscapeStart, ScriptDataEscapeStartDash,
  ScriptDataEscaped, ScriptDataEscapedDash, ScriptDataEscapedDashDash,
  ScriptDataEscapedLessThanSign, ScriptDataEscapedEndTagOpen, ScriptDataEscapedEndTagName,
  ScriptDataDoubleEscapeStart, ScriptDataDoubleEscaped, ScriptDataDoubleEscapedDash,
  ScriptDataDoubleEscapedDashDash, ScriptDataDoubleEscapedLessThanSign,
  ScriptDataDoubleEscapeEnd,
  BeforeAttributeName, AttributeName, AfterAttributeName, BeforeAttributeValue,
  AttributeValueDoubleQuoted, AttributeValueSingleQuoted, AttributeValueUnquoted,
  AfterAttributeValueQuoted, SelfClosingStartTag,
  BogusComment, MarkupDeclarationOpen,
  CommentStart, CommentStartDash, Comment,
  CommentLessThanSign, CommentLessThanSignBang, CommentLessThanSignBangDash,
  CommentLessThanSignBangDashDash, CommentEndDash, CommentEnd, CommentEndBang,
  Doctype, BeforeDoctypeName, DoctypeName, AfterDoctypeName,
  AfterDoctypePublicKeyword, BeforeDoctypePublicIdentifier,
  DoctypePublicIdentifierDoubleQuoted, DoctypePublicIdentifierSingleQuoted,
  AfterDoctypePublicIdentifier, BetweenDoctypePublicAndSystemIdentifiers,
  AfterDoctypeSystemKeyword, BeforeDoctypeSystemIdentifier,
  DoctypeSystemIdentifierDoubleQuoted, DoctypeSystemIdentifierSingleQuoted,
  AfterDoctypeSystemIdentifier, BogusDoctype,
  CharacterReference, NamedCharacterReference, AmbiguousAmpersand,
  NumericCharacterReference, HexadecimalCharacterReferenceStart,
  DecimalCharacterReferenceStart, HexadecimalCharacterReference,
  DecimalCharacterReference, NumericCharacterReferenceEnd,
};
// LE GARDE DU COMPILATEUR SUR LE COMPTE. Ajouter un état sans revenir ici ne
// compile pas ; en retirer un non plus. C'est la seule forme exécutable de la
// phrase « soixante-dix-sept, et pas quatre-vingts ».
static_assert(static_cast<size_t>(TokState::NumericCharacterReferenceEnd) + 1 == 77,
              "77 etats : 80 dans la norme, moins les trois CdataSection* (decision 6)");
```

```cpp
// ---- la partie privée qui change
 private:
  enum class Step : uint8_t { Continue, NeedInput, Interrupted };
  [[nodiscard]] Step step(Interrupt& in);
  // -1 = INDÉCIDABLE (il faut plus d'octets ET le flux n'est pas clos), 0 = non,
  // 1 = oui. ⚠️ C'EST LE SEUL ENDROIT OÙ closed() EST CONSULTÉ, et c'est ce qui
  // ferme LE défaut classique d'un tokeniseur reprenable : `<!DOCTYPE`, `<!--`
  // et `</scr`+`ipt>` à cheval sur deux tranches.
  [[nodiscard]] int match_ahead(std::string_view s, bool sans_casse) const;
  void emit(Token t);
  void emit_literal(std::string_view s, size_t depuis);
  void emit_resolved(char32_t a, char32_t b, size_t debut, size_t fin);
  void finish_tag();
  [[nodiscard]] bool in_attribute_return_state() const;
  [[nodiscard]] std::string& attr_value();

  InputStream& in_;
  TokState state_ = TokState::Data;
  TokState return_state_ = TokState::Data;   // références de caractères
  ContentMode mode_ = ContentMode::Data;
  std::string appropriate_end_tag_;
  std::string temp_;                          // le « temporary buffer » de la norme
  std::optional<Token> current_;              // LE JETON PARTIEL, entre deux appels
  size_t token_offset_ = 0;                   // décalage du prochain jeton à naître
  size_t tag_start_ = 0;                      // décalage du '<' courant
  size_t char_ref_start_ = 0;                 // décalage du '&' courant
  char32_t char_ref_code_ = 0;
  // ⚠️ TROIS MEMBRES QUE LA SPEC N'ÉNUMÈRE PAS, ET LEUR RAISON.
  //  - `out_` : « flush code points consumed as a character reference » émet N
  //    jetons d'un coup, et un index dans temp_ serait un 78e état déguisé.
  //  - `attrs_`/`self_closing_` : les états d'attributs sont PARTAGÉS entre
  //    balise ouvrante et fermante, mais EndTagToken::attrs et ::self_closing
  //    sont COUPÉS (§15.2, « aucun jalon ne les lit, la norme les jette »). Il
  //    faut donc les garer quelque part avant de les jeter.
  std::deque<Token> out_;
  std::vector<Attribute> attrs_;
  size_t attr_index_ = 0;                     // INDEX, jamais un pointeur : le
  bool self_closing_ = false;                 // vector réalloue sous ASan
  bool done_ = false;
```

**3b — `tools/vecteurs.py --entites` : la table, HORS LIGNE, une fois**

```python
# tools/vecteurs.py -- second mode. Même doctrine que les vecteurs d'URL : les
# tables de la norme sont de la DONNÉE, pas de l'implémentation, et json est
# dans la bibliothèque standard de Python, jamais dans le binaire termos.
#
# Usage :
#     curl -sS -o /var/tmp/entities.json https://html.spec.whatwg.org/entities.json
#     python3 tools/vecteurs.py --entites /var/tmp/entities.json src/web/html/entities.hpp
def convert_entities(src, dst):
    import datetime
    import hashlib
    import json
    brut = open(src, 'rb').read()
    sha = hashlib.sha256(brut).hexdigest()
    data = json.loads(brut)
    # ⚠️ LE COMPTE EN DUR EST LA GARDE, ET IL EST ICI PLUTOT QU'EN C++ AUSSI :
    # un telechargement tronque, ou une page d'erreur HTML renommee .json,
    # produirait une table courte -- et le tokeniseur passerait au vert en
    # resolvant MOINS d'entites, ce que rien d'autre ne verrait.
    if len(data) != 2231:
        raise SystemExit("entities.json : %d entrees, attendu 2231" % len(data))
    lignes = []
    plus_long = 0
    # Tri sur les octets du nom : c'est exactement l'ordre que
    # std::string_view::operator< compare, et la dichotomie en depend.
    for cle in sorted(data):
        nom = cle[1:]                      # sans le '&' ; le ';' final RESTE
        cps = data[cle]["codepoints"]
        a = cps[0]
        b = cps[1] if len(cps) > 1 else 0
        assert len(cps) <= 2, cle
        plus_long = max(plus_long, len(nom))
        lignes.append('    {"%s", 0x%04X, 0x%04X},' % (nom, a, b))
    with open(dst, 'w') as f:
        f.write('// GENERE PAR tools/vecteurs.py --entites -- NE PAS EDITER A LA MAIN.\n')
        f.write('// Source : https://html.spec.whatwg.org/entities.json\n')
        f.write('// SHA-256 amont : %s\n' % sha)
        f.write('// Converti le : %s\n' % datetime.date.today().isoformat())
        f.write('// Entrees : %d   Nom le plus long : %d octets\n' % (len(lignes), plus_long))
        f.write(EN_TETE_ENTITES % {'count': len(lignes), 'maxname': plus_long})
        f.write('\n'.join(lignes))
        f.write(PIED_ENTITES)
```

```cpp
// src/web/html/entities.hpp -- la partie écrite par le gabarit (EN_TETE/PIED)
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

// ⚠️ `inline constexpr std::array` DE string_view, TRIÉE À LA COMPILATION, plus
// une recherche dichotomique. JAMAIS une std::map construite au chargement :
// CMakeLists.txt:17 globe src/**/*.cpp en RÉCURSIF dans sshos_core, donc tout
// constructeur global non trivial écrit ici s'exécuterait dans LE DÉMON, à
// chaque démarrage du bureau, y compris quand aucun navigateur n'est ouvert.
// Vérifiable : nm libsshos_core.a | grep _GLOBAL__sub_I_ | grep web
namespace sshos::web::html::entities {

// `b == 0` quand la référence rend UN seul point de code. Aucune entrée de la
// table n'en rend plus de deux (vérifié par l'assertion du convertisseur).
struct Entry { std::string_view name; char32_t a; char32_t b; };

inline constexpr size_t kCount = 2231;
// « CounterClockwiseContourIntegral; » -- et c'est CE nombre qui justifie
// InputStream::kUnconsumeMargin (tâche 4).
inline constexpr size_t kMaxNameBytes = 32;

inline constexpr std::array<Entry, kCount> kTable = {{
    /* … 2 231 lignes générées … */
}};

[[nodiscard]] inline const Entry* find(std::string_view name) {
  const auto it = std::lower_bound(kTable.begin(), kTable.end(), name,
                                   [](const Entry& e, std::string_view n) { return e.name < n; });
  return (it != kTable.end() && it->name == name) ? &*it : nullptr;
}

// « Reste-t-il une entrée dont `p` est un préfixe ? » -- c'est la question que
// pose la règle du PLUS LONG PRÉFIXE, et sans elle la boucle de
// NamedCharacterReference ne saurait pas quand s'arrêter.
[[nodiscard]] inline bool has_prefix(std::string_view p) {
  const auto it = std::lower_bound(kTable.begin(), kTable.end(), p,
                                   [](const Entry& e, std::string_view n) { return e.name < n; });
  return it != kTable.end() && it->name.size() >= p.size() && it->name.substr(0, p.size()) == p;
}

}  // namespace sshos::web::html::entities
```

**3c — `src/web/html/tokenizer.cpp` : le pilote, l'émission, et l'étendue**

```cpp
namespace {
[[nodiscard]] bool alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
[[nodiscard]] bool alnum(int c) { return alpha(c) || (c >= '0' && c <= '9'); }
[[nodiscard]] bool ws(int c) { return c == '\t' || c == '\n' || c == '\f' || c == ' '; }
[[nodiscard]] char bas(int c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); }
constexpr char32_t kFffd = 0xFFFD;
}  // namespace

Tokenizer::Tokenizer(InputStream& in) : in_(in) {}
TokState Tokenizer::state_for_tests() const { return state_; }

void Tokenizer::set_content_mode(ContentMode m, std::string_view appropriate_end_tag) {
  // POSÉS PAR LE CONSTRUCTEUR D'ARBRE, jamais devinés ici -- c'est le WHATWG qui
  // l'exige, et c'est ce qui rend les deux modules séparables : le tokeniseur ne
  // connaît PAS la liste des éléments concernés.
  mode_ = m;
  appropriate_end_tag_.assign(appropriate_end_tag);
  switch (m) {
    case ContentMode::Data:       state_ = TokState::Data; break;
    case ContentMode::Rcdata:     state_ = TokState::Rcdata; break;
    case ContentMode::Rawtext:    state_ = TokState::Rawtext; break;
    case ContentMode::ScriptData: state_ = TokState::ScriptData; break;
    case ContentMode::Plaintext:  state_ = TokState::Plaintext; break;
  }
}

Yield Tokenizer::next(Token& out, Interrupt& in) {
  for (;;) {
    if (!out_.empty()) {
      out = std::move(out_.front());
      out_.pop_front();
      return Yield::Token;
    }
    if (done_) return Yield::Done;
    switch (step(in)) {
      case Step::Continue:    break;
      case Step::NeedInput:   return Yield::NeedInput;
      case Step::Interrupted: return Yield::Interrupted;   // L'ÉTAT RESTE REPRENABLE
    }
  }
}

// L'ÉTENDUE DE CHAQUE JETON, ET C'EST L'ORACLE O3 QUI LA JUGE : `token_offset_`
// est TOUJOURS la fin du jeton précédent, et `end` est TOUJOURS in_.pos() au
// moment de l'émission. La partition tient donc PAR CONSTRUCTION -- et c'est
// voulu : ce qu'O3 vérifie alors, ce n'est plus l'arithmétique du tokeniseur,
// c'est que `InputStream::pos()` reste un décalage DOCUMENT à travers la
// compaction. C'est exactement ce qu'on veut qu'elle tue.
void Tokenizer::emit(Token t) {
  const size_t fin = in_.pos();
  std::visit([&](auto& tok) { tok.offset = token_offset_; tok.end = fin; }, t);
  token_offset_ = fin;
  if (std::holds_alternative<EofToken>(t)) done_ = true;
  out_.push_back(std::move(t));
}

// Émet UN CharacterToken PAR OCTET, avec une étendue d'un octet chacun. C'est ce
// que « flush code points consumed as a character reference » exige quand la
// référence n'en était pas une : les octets sont dans le flux, contigus, et
// chacun doit porter SON décalage -- sinon O3 voit un trou.
void Tokenizer::emit_literal(std::string_view s, size_t depuis) {
  for (size_t i = 0; i < s.size(); ++i) {
    CharacterToken c;
    c.ch = static_cast<unsigned char>(s[i]);
    c.offset = depuis + i;
    c.end = depuis + i + 1;
    out_.push_back(c);
  }
  token_offset_ = depuis + s.size();
}

// UNE RÉFÉRENCE RÉSOLUE PEUT RENDRE DEUX POINTS DE CODE POUR UNE SEULE ÉTENDUE
// SOURCE. RÈGLE, ET ELLE EST CELLE QUE text_in_range() LIRA : LE PREMIER porte
// TOUTE l'étendue de la référence, le SECOND porte une étendue VIDE à sa fin.
// La partition d'O3 reste exacte (une étendue vide ne casse pas
// `tok[i].end == tok[i+1].offset`), et une sélection qui attrape le premier
// attrape la référence entière -- ce qui est le comportement voulu : on ne
// sélectionne pas la moitié d'un `&NotEqualTilde;`.
void Tokenizer::emit_resolved(char32_t a, char32_t b, size_t debut, size_t fin) {
  CharacterToken c1; c1.ch = a; c1.offset = debut; c1.end = fin;
  out_.push_back(c1);
  if (b != 0) {
    CharacterToken c2; c2.ch = b; c2.offset = fin; c2.end = fin;
    out_.push_back(c2);
  }
  token_offset_ = fin;
}

int Tokenizer::match_ahead(std::string_view s, bool sans_casse) const {
  for (size_t k = 0; k < s.size(); ++k) {
    const int c = in_.peek(k);
    if (c < 0) return in_.closed() ? 0 : -1;   // ⚠️ -1 SEULEMENT SI PAS CLOS
    const char x = sans_casse ? bas(c) : static_cast<char>(c);
    const char y = sans_casse ? bas(s[k]) : s[k];
    if (x != y) return 0;
  }
  return 1;
}

// La règle du doublon WHATWG, appliquée à l'émission : LE PREMIER GAGNE, ce qui,
// en analyse par ajout seul, EST l'ordre d'arbre.
void Tokenizer::finish_tag() {
  if (auto* s = std::get_if<StartTagToken>(&*current_)) {
    for (Attribute& a : attrs_) {
      const bool deja = std::any_of(s->attrs.begin(), s->attrs.end(),
                                    [&a](const Attribute& x) { return x.name == a.name; });
      if (!deja) s->attrs.push_back(std::move(a));
    }
    s->self_closing = self_closing_;
  }
  // ⚠️ POUR UNE BALISE FERMANTE, attrs_ ET self_closing_ SONT JETÉS, ET C'EST
  // LA NORME : les attributs d'une balise fermante sont une erreur d'analyse.
  // §15.2 les a coupés du type ; ils sont parcourus ici pour être perdus.
  attrs_.clear();
  self_closing_ = false;
  emit(std::move(*current_));
  current_.reset();
}

bool Tokenizer::in_attribute_return_state() const {
  return return_state_ == TokState::AttributeValueDoubleQuoted ||
         return_state_ == TokState::AttributeValueSingleQuoted ||
         return_state_ == TokState::AttributeValueUnquoted;
}

std::string& Tokenizer::attr_value() { return attrs_[attr_index_].value; }
```

**3d — `Tokenizer::step()` : la machine, et l'unique consultation d'`Interrupt`**

```cpp
Tokenizer::Step Tokenizer::step(Interrupt& in) {
  // ⚠️ UNE FOIS PAR OCTET CONSOMMÉ, EN UN SEUL ENDROIT -- pas une fois par
  // JETON ÉMIS. Trois familles d'états peuvent avaler 8 Mio sans produire un
  // seul jeton (RAWTEXT/ScriptData, Comment, BogusComment) ; un poll() par
  // jeton ne les couvrirait pas du tout. poll() ne consulte sa source qu'un
  // passage sur kPollInterval (256), donc le grain de l'octet est GRATUIT --
  // c'est la transposition exacte du grain du GLYPHE de wrap_line()
  // (page.cpp, ruling T7-R3 du J1).
  in.poll();
  if (in.stopped()) return Step::Interrupted;   // AVANT toute consommation :
                                                // l'état reste tel quel
  const int c = in_.peek();
  const bool eof = (c < 0);
  if (eof && !in_.closed()) return Step::NeedInput;

  switch (state_) {
    // ---------------------------------------------------------------- texte
    case TokState::Data:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '&') { return_state_ = TokState::Data; state_ = TokState::CharacterReference;
                      char_ref_start_ = in_.pos(); temp_ = "&"; (void)in_.next();
                      return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next(); state_ = TokState::TagOpen;
                      return Step::Continue; }
      (void)in_.next();
      { CharacterToken t; t.ch = (c == 0) ? kFffd : static_cast<char32_t>(c); emit(t); }
      return Step::Continue;

    case TokState::Rcdata:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '&') { return_state_ = TokState::Rcdata; state_ = TokState::CharacterReference;
                      char_ref_start_ = in_.pos(); temp_ = "&"; (void)in_.next();
                      return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next();
                      state_ = TokState::RcdataLessThanSign; return Step::Continue; }
      (void)in_.next();
      { CharacterToken t; t.ch = (c == 0) ? kFffd : static_cast<char32_t>(c); emit(t); }
      return Step::Continue;

    case TokState::Rawtext:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next();
                      state_ = TokState::RawtextLessThanSign; return Step::Continue; }
      (void)in_.next();
      { CharacterToken t; t.ch = (c == 0) ? kFffd : static_cast<char32_t>(c); emit(t); }
      return Step::Continue;

    case TokState::ScriptData:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next();
                      state_ = TokState::ScriptDataLessThanSign; return Step::Continue; }
      (void)in_.next();
      { CharacterToken t; t.ch = (c == 0) ? kFffd : static_cast<char32_t>(c); emit(t); }
      return Step::Continue;

    case TokState::Plaintext:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      { CharacterToken t; t.ch = (c == 0) ? kFffd : static_cast<char32_t>(c); emit(t); }
      return Step::Continue;

    // ------------------------------------------------------------- balises
    case TokState::TagOpen:
      if (eof) { emit_literal("<", tag_start_); emit(EofToken{}); return Step::Continue; }
      if (c == '!') { (void)in_.next(); state_ = TokState::MarkupDeclarationOpen;
                      return Step::Continue; }
      if (c == '/') { (void)in_.next(); state_ = TokState::EndTagOpen; return Step::Continue; }
      if (alpha(c)) { current_ = StartTagToken{}; std::get<StartTagToken>(*current_).name.clear();
                      state_ = TokState::TagName; return Step::Continue; }
      if (c == '?') { current_ = CommentToken{}; state_ = TokState::BogusComment;
                      return Step::Continue; }
      emit_literal("<", tag_start_);          // `<` littéral, et on RECONSOMME
      state_ = TokState::Data;
      return Step::Continue;

    case TokState::EndTagOpen:
      if (eof) { emit_literal("</", tag_start_); emit(EofToken{}); return Step::Continue; }
      if (alpha(c)) { current_ = EndTagToken{}; state_ = TokState::TagName;
                      return Step::Continue; }
      if (c == '>') { (void)in_.next(); token_offset_ = in_.pos();   // `</>` : rien du tout
                      state_ = TokState::Data; return Step::Continue; }
      current_ = CommentToken{};
      state_ = TokState::BogusComment;
      return Step::Continue;

    case TokState::TagName: {
      if (eof) { emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      if (ws(c)) { state_ = TokState::BeforeAttributeName; return Step::Continue; }
      if (c == '/') { state_ = TokState::SelfClosingStartTag; return Step::Continue; }
      if (c == '>') { finish_tag(); state_ = TokState::Data; return Step::Continue; }
      std::string& n = std::holds_alternative<StartTagToken>(*current_)
                           ? std::get<StartTagToken>(*current_).name
                           : std::get<EndTagToken>(*current_).name;
      n += (c == 0) ? '\xEF' : bas(c);        // U+FFFD encodé plus bas si besoin
      if (c == 0) { n += '\xBF'; n += '\xBD'; }
      return Step::Continue;
    }

    // ------------------------ RCDATA / RAWTEXT / SCRIPT : la fermante propre
    // Les trois familles partagent EXACTEMENT la même forme ; elles sont
    // écrites trois fois parce que la norme les nomme trois fois et que les
    // fusionner rendrait un correctif de l'une invisible dans les deux autres.
    case TokState::RcdataLessThanSign:
    case TokState::RawtextLessThanSign:
    case TokState::ScriptDataLessThanSign: {
      const bool script = (state_ == TokState::ScriptDataLessThanSign);
      if (!eof && c == '/') { (void)in_.next(); temp_.clear();
                              state_ = (state_ == TokState::RcdataLessThanSign)
                                           ? TokState::RcdataEndTagOpen
                                           : (state_ == TokState::RawtextLessThanSign
                                                  ? TokState::RawtextEndTagOpen
                                                  : TokState::ScriptDataEndTagOpen);
                              return Step::Continue; }
      if (script && !eof && c == '!') { (void)in_.next();
                                        emit_literal("<!", tag_start_);
                                        state_ = TokState::ScriptDataEscapeStart;
                                        return Step::Continue; }
      emit_literal("<", tag_start_);
      state_ = script ? TokState::ScriptData
                      : (mode_ == ContentMode::Rcdata ? TokState::Rcdata : TokState::Rawtext);
      return Step::Continue;
    }

    case TokState::RcdataEndTagOpen:
    case TokState::RawtextEndTagOpen:
    case TokState::ScriptDataEndTagOpen:
      if (!eof && alpha(c)) {
        current_ = EndTagToken{};
        state_ = (state_ == TokState::RcdataEndTagOpen)
                     ? TokState::RcdataEndTagName
                     : (state_ == TokState::RawtextEndTagOpen ? TokState::RawtextEndTagName
                                                              : TokState::ScriptDataEndTagName);
        return Step::Continue;
      }
      emit_literal("</", tag_start_);
      state_ = (mode_ == ContentMode::Rcdata) ? TokState::Rcdata
             : (mode_ == ContentMode::ScriptData ? TokState::ScriptData : TokState::Rawtext);
      return Step::Continue;

    case TokState::RcdataEndTagName:
    case TokState::RawtextEndTagName:
    case TokState::ScriptDataEndTagName:
    case TokState::ScriptDataEscapedEndTagName: {
      // « APPROPRIATE END TAG » : la fermante ne compte QUE si son nom est
      // celui que le constructeur d'arbre a annoncé. `</styl>` dans un <style>
      // reste du texte, et c'est le cas qui le prouve.
      EndTagToken& e = std::get<EndTagToken>(*current_);
      if (!eof && alnum(c)) { (void)in_.next(); e.name += bas(c); temp_ += static_cast<char>(c);
                              return Step::Continue; }
      const bool bonne = (e.name == appropriate_end_tag_);
      if (bonne && !eof && (ws(c) || c == '/' || c == '>')) {
        (void)in_.next();
        if (ws(c)) { state_ = TokState::BeforeAttributeName; return Step::Continue; }
        if (c == '/') { state_ = TokState::SelfClosingStartTag; return Step::Continue; }
        finish_tag();
        state_ = TokState::Data;
        return Step::Continue;
      }
      emit_literal("</" + temp_, tag_start_);
      current_.reset();
      state_ = (state_ == TokState::ScriptDataEscapedEndTagName)
                   ? TokState::ScriptDataEscaped
                   : (mode_ == ContentMode::Rcdata
                          ? TokState::Rcdata
                          : (mode_ == ContentMode::ScriptData ? TokState::ScriptData
                                                              : TokState::Rawtext));
      return Step::Continue;
    }

    // ------------------- <script> échappé, et le double échappement (6 états)
    case TokState::ScriptDataEscapeStart:
      if (!eof && c == '-') { (void)in_.next(); emit_literal("-", in_.pos() - 1);
                              state_ = TokState::ScriptDataEscapeStartDash;
                              return Step::Continue; }
      state_ = TokState::ScriptData;
      return Step::Continue;

    case TokState::ScriptDataEscapeStartDash:
      if (!eof && c == '-') { (void)in_.next(); emit_literal("-", in_.pos() - 1);
                              state_ = TokState::ScriptDataEscapedDashDash;
                              return Step::Continue; }
      state_ = TokState::ScriptData;
      return Step::Continue;

    case TokState::ScriptDataEscaped:
    case TokState::ScriptDataDoubleEscaped: {
      const bool dbl = (state_ == TokState::ScriptDataDoubleEscaped);
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '-') { (void)in_.next();
                      { CharacterToken t; t.ch = U'-'; emit(t); }
                      state_ = dbl ? TokState::ScriptDataDoubleEscapedDash
                                   : TokState::ScriptDataEscapedDash;
                      return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next();
                      if (dbl) { emit_literal("<", tag_start_);
                                 state_ = TokState::ScriptDataDoubleEscapedLessThanSign; }
                      else { state_ = TokState::ScriptDataEscapedLessThanSign; }
                      return Step::Continue; }
      (void)in_.next();
      { CharacterToken t; t.ch = (c == 0) ? kFffd : static_cast<char32_t>(c); emit(t); }
      return Step::Continue;
    }

    case TokState::ScriptDataEscapedDash:
    case TokState::ScriptDataEscapedDashDash:
    case TokState::ScriptDataDoubleEscapedDash:
    case TokState::ScriptDataDoubleEscapedDashDash: {
      const bool dbl = (state_ == TokState::ScriptDataDoubleEscapedDash ||
                        state_ == TokState::ScriptDataDoubleEscapedDashDash);
      const bool ddash = (state_ == TokState::ScriptDataEscapedDashDash ||
                          state_ == TokState::ScriptDataDoubleEscapedDashDash);
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '-') { (void)in_.next(); { CharacterToken t; t.ch = U'-'; emit(t); }
                      state_ = dbl ? TokState::ScriptDataDoubleEscapedDashDash
                                   : TokState::ScriptDataEscapedDashDash;
                      return Step::Continue; }
      if (c == '<') { tag_start_ = in_.pos(); (void)in_.next();
                      if (dbl) { emit_literal("<", tag_start_);
                                 state_ = TokState::ScriptDataDoubleEscapedLessThanSign; }
                      else { state_ = TokState::ScriptDataEscapedLessThanSign; }
                      return Step::Continue; }
      if (ddash && c == '>') { (void)in_.next(); { CharacterToken t; t.ch = U'>'; emit(t); }
                               state_ = TokState::ScriptData; return Step::Continue; }
      (void)in_.next();
      { CharacterToken t; t.ch = (c == 0) ? kFffd : static_cast<char32_t>(c); emit(t); }
      state_ = dbl ? TokState::ScriptDataDoubleEscaped : TokState::ScriptDataEscaped;
      return Step::Continue;
    }

    case TokState::ScriptDataEscapedLessThanSign:
      if (!eof && c == '/') { (void)in_.next(); temp_.clear();
                              state_ = TokState::ScriptDataEscapedEndTagOpen;
                              return Step::Continue; }
      if (!eof && alpha(c)) { temp_.clear(); emit_literal("<", tag_start_);
                              state_ = TokState::ScriptDataDoubleEscapeStart;
                              return Step::Continue; }
      emit_literal("<", tag_start_);
      state_ = TokState::ScriptDataEscaped;
      return Step::Continue;

    case TokState::ScriptDataEscapedEndTagOpen:
      if (!eof && alpha(c)) { current_ = EndTagToken{};
                              state_ = TokState::ScriptDataEscapedEndTagName;
                              return Step::Continue; }
      emit_literal("</", tag_start_);
      state_ = TokState::ScriptDataEscaped;
      return Step::Continue;

    case TokState::ScriptDataDoubleEscapeStart:
    case TokState::ScriptDataDoubleEscapeEnd: {
      const bool debut = (state_ == TokState::ScriptDataDoubleEscapeStart);
      if (!eof && (ws(c) || c == '/' || c == '>')) {
        (void)in_.next();
        { CharacterToken t; t.ch = static_cast<char32_t>(c); emit(t); }
        const bool bascule = (temp_ == "script");
        state_ = debut ? (bascule ? TokState::ScriptDataDoubleEscaped
                                  : TokState::ScriptDataEscaped)
                       : (bascule ? TokState::ScriptDataEscaped
                                  : TokState::ScriptDataDoubleEscaped);
        return Step::Continue;
      }
      if (!eof && alnum(c)) { (void)in_.next(); temp_ += bas(c);
                              { CharacterToken t; t.ch = static_cast<char32_t>(c); emit(t); }
                              return Step::Continue; }
      state_ = debut ? TokState::ScriptDataEscaped : TokState::ScriptDataDoubleEscaped;
      return Step::Continue;
    }

    case TokState::ScriptDataDoubleEscapedLessThanSign:
      if (!eof && c == '/') { (void)in_.next(); temp_.clear();
                              { CharacterToken t; t.ch = U'/'; emit(t); }
                              state_ = TokState::ScriptDataDoubleEscapeEnd;
                              return Step::Continue; }
      state_ = TokState::ScriptDataDoubleEscaped;
      return Step::Continue;

    // ----------------------------------------------------------- attributs
    case TokState::BeforeAttributeName:
      if (eof || c == '/' || c == '>') { state_ = TokState::AfterAttributeName;
                                         return Step::Continue; }
      if (ws(c)) { (void)in_.next(); return Step::Continue; }
      if (c == '=') { (void)in_.next(); attrs_.push_back(Attribute{"=", ""});
                      attr_index_ = attrs_.size() - 1; state_ = TokState::AttributeName;
                      return Step::Continue; }
      attrs_.push_back(Attribute{});
      attr_index_ = attrs_.size() - 1;
      state_ = TokState::AttributeName;
      return Step::Continue;

    case TokState::AttributeName:
      if (eof || ws(c) || c == '/' || c == '>') { state_ = TokState::AfterAttributeName;
                                                  return Step::Continue; }
      (void)in_.next();
      if (c == '=') { state_ = TokState::BeforeAttributeValue; return Step::Continue; }
      if (c == 0) { attrs_[attr_index_].name += "\xEF\xBF\xBD"; return Step::Continue; }
      attrs_[attr_index_].name += bas(c);
      return Step::Continue;

    case TokState::AfterAttributeName:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next(); return Step::Continue; }
      if (c == '/') { (void)in_.next(); state_ = TokState::SelfClosingStartTag;
                      return Step::Continue; }
      if (c == '=') { (void)in_.next(); state_ = TokState::BeforeAttributeValue;
                      return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      attrs_.push_back(Attribute{});
      attr_index_ = attrs_.size() - 1;
      state_ = TokState::AttributeName;
      return Step::Continue;

    case TokState::BeforeAttributeValue:
      if (!eof && ws(c)) { (void)in_.next(); return Step::Continue; }
      if (!eof && c == '"') { (void)in_.next(); state_ = TokState::AttributeValueDoubleQuoted;
                              return Step::Continue; }
      if (!eof && c == '\'') { (void)in_.next(); state_ = TokState::AttributeValueSingleQuoted;
                               return Step::Continue; }
      if (!eof && c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                              return Step::Continue; }
      state_ = TokState::AttributeValueUnquoted;
      return Step::Continue;

    case TokState::AttributeValueDoubleQuoted:
    case TokState::AttributeValueSingleQuoted:
    case TokState::AttributeValueUnquoted: {
      const char q = (state_ == TokState::AttributeValueDoubleQuoted) ? '"'
                   : (state_ == TokState::AttributeValueSingleQuoted) ? '\'' : '\0';
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (q != '\0' && c == q) { (void)in_.next(); state_ = TokState::AfterAttributeValueQuoted;
                                 return Step::Continue; }
      if (q == '\0' && ws(c)) { (void)in_.next(); state_ = TokState::BeforeAttributeName;
                                return Step::Continue; }
      if (q == '\0' && c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                                   return Step::Continue; }
      if (c == '&') { return_state_ = state_; state_ = TokState::CharacterReference;
                      char_ref_start_ = in_.pos(); temp_ = "&"; (void)in_.next();
                      return Step::Continue; }
      (void)in_.next();
      if (c == 0) { attrs_[attr_index_].value += "\xEF\xBF\xBD"; return Step::Continue; }
      attrs_[attr_index_].value += static_cast<char>(c);
      return Step::Continue;
    }

    case TokState::AfterAttributeValueQuoted:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next(); state_ = TokState::BeforeAttributeName;
                   return Step::Continue; }
      if (c == '/') { (void)in_.next(); state_ = TokState::SelfClosingStartTag;
                      return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      state_ = TokState::BeforeAttributeName;
      return Step::Continue;

    case TokState::SelfClosingStartTag:
      if (eof) { emit(EofToken{}); return Step::Continue; }
      if (c == '>') { (void)in_.next(); self_closing_ = true; finish_tag();
                      state_ = TokState::Data; return Step::Continue; }
      state_ = TokState::BeforeAttributeName;
      return Step::Continue;

    // ------------------------------------------------------- commentaires
    case TokState::MarkupDeclarationOpen: {
      // ⚠️ LES TROIS COMPARAISONS MULTI-OCTETS DU TOKENISEUR SONT ICI, ET
      // C'EST ICI QUE closed() DÉCIDE. Sans le -1 de match_ahead(), `<!--`
      // coupé entre deux tranches devient un commentaire bogué, et O1 le voit.
      const int tiret = match_ahead("--", false);
      if (tiret < 0) return Step::NeedInput;
      if (tiret == 1) { (void)in_.next(); (void)in_.next(); current_ = CommentToken{};
                        state_ = TokState::CommentStart; return Step::Continue; }
      const int dt = match_ahead("DOCTYPE", true);
      if (dt < 0) return Step::NeedInput;
      if (dt == 1) { for (int k = 0; k < 7; ++k) (void)in_.next();
                     state_ = TokState::Doctype; return Step::Continue; }
      // ⚠️ `<![CDATA[` N'A PAS D'ÉTAT ICI (décision 6) : il devient un
      // commentaire bogué, ce QUI EST LE COMPORTEMENT CORRECT hors espace de
      // noms étranger. Les trois états CdataSection* reviennent au J5a.
      current_ = CommentToken{};
      state_ = TokState::BogusComment;
      return Step::Continue;
    }

    case TokState::BogusComment:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      if (c == '>') { finish_tag(); state_ = TokState::Data; return Step::Continue; }
      std::get<CommentToken>(*current_).data += (c == 0) ? "\xEF\xBF\xBD"
                                                         : std::string(1, static_cast<char>(c));
      return Step::Continue;

    case TokState::CommentStart:
      if (!eof && c == '-') { (void)in_.next(); state_ = TokState::CommentStartDash;
                              return Step::Continue; }
      if (!eof && c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                              return Step::Continue; }
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::CommentStartDash:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (c == '-') { (void)in_.next(); state_ = TokState::CommentEnd; return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      std::get<CommentToken>(*current_).data += '-';
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::Comment:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      if (c == '<') { std::get<CommentToken>(*current_).data += '<';
                      state_ = TokState::CommentLessThanSign; return Step::Continue; }
      if (c == '-') { state_ = TokState::CommentEndDash; return Step::Continue; }
      std::get<CommentToken>(*current_).data += (c == 0) ? "\xEF\xBF\xBD"
                                                         : std::string(1, static_cast<char>(c));
      return Step::Continue;

    case TokState::CommentLessThanSign:
      if (!eof && c == '!') { (void)in_.next(); std::get<CommentToken>(*current_).data += '!';
                              state_ = TokState::CommentLessThanSignBang;
                              return Step::Continue; }
      if (!eof && c == '<') { (void)in_.next(); std::get<CommentToken>(*current_).data += '<';
                              return Step::Continue; }
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::CommentLessThanSignBang:
      if (!eof && c == '-') { (void)in_.next();
                              state_ = TokState::CommentLessThanSignBangDash;
                              return Step::Continue; }
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::CommentLessThanSignBangDash:
      if (!eof && c == '-') { (void)in_.next();
                              state_ = TokState::CommentLessThanSignBangDashDash;
                              return Step::Continue; }
      state_ = TokState::CommentEndDash;
      return Step::Continue;

    case TokState::CommentLessThanSignBangDashDash:
      state_ = TokState::CommentEnd;
      return Step::Continue;

    case TokState::CommentEndDash:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (c == '-') { (void)in_.next(); state_ = TokState::CommentEnd; return Step::Continue; }
      std::get<CommentToken>(*current_).data += '-';
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::CommentEnd:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      if (c == '!') { (void)in_.next(); state_ = TokState::CommentEndBang;
                      return Step::Continue; }
      if (c == '-') { (void)in_.next(); std::get<CommentToken>(*current_).data += '-';
                      return Step::Continue; }
      std::get<CommentToken>(*current_).data += "--";
      state_ = TokState::Comment;
      return Step::Continue;

    case TokState::CommentEndBang:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (c == '-') { (void)in_.next(); std::get<CommentToken>(*current_).data += "--!";
                      state_ = TokState::CommentEndDash; return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      std::get<CommentToken>(*current_).data += "--!";
      state_ = TokState::Comment;
      return Step::Continue;

    // ----------------------------------------------------------- DOCTYPE
    // LES SEPT TRANSITIONS QUI PRODUISENT public_id, system_id ET
    // force_quirks. Elles sont écrites MAINTENANT parce que ces trois champs
    // sont leur RÉSULTAT (§15.1, n° 11) : ne pas les poser, c'est ne pas
    // écrire ces transitions, et rien ne les redemandera au J4.
    case TokState::Doctype:
      if (eof) { current_ = DoctypeToken{};
                 std::get<DoctypeToken>(*current_).force_quirks = true;
                 finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next(); }
      state_ = TokState::BeforeDoctypeName;
      return Step::Continue;

    case TokState::BeforeDoctypeName:
      if (eof) { current_ = DoctypeToken{};
                 std::get<DoctypeToken>(*current_).force_quirks = true;
                 finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next(); return Step::Continue; }
      current_ = DoctypeToken{};
      if (c == '>') { (void)in_.next();
                      std::get<DoctypeToken>(*current_).force_quirks = true;
                      finish_tag(); state_ = TokState::Data; return Step::Continue; }
      state_ = TokState::DoctypeName;
      std::get<DoctypeToken>(*current_).has_name = true;
      return Step::Continue;

    case TokState::DoctypeName: {
      if (eof) { std::get<DoctypeToken>(*current_).force_quirks = true; finish_tag();
                 emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      DoctypeToken& d = std::get<DoctypeToken>(*current_);
      if (ws(c)) { state_ = TokState::AfterDoctypeName; return Step::Continue; }
      if (c == '>') { finish_tag(); state_ = TokState::Data; return Step::Continue; }
      d.name += (c == 0) ? '\xEF' : bas(c);
      if (c == 0) { d.name += '\xBF'; d.name += '\xBD'; }
      return Step::Continue;
    }

    case TokState::AfterDoctypeName: {
      if (eof) { std::get<DoctypeToken>(*current_).force_quirks = true; finish_tag();
                 emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next(); return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      const int pub = match_ahead("PUBLIC", true);
      if (pub < 0) return Step::NeedInput;
      if (pub == 1) { for (int k = 0; k < 6; ++k) (void)in_.next();
                      state_ = TokState::AfterDoctypePublicKeyword; return Step::Continue; }
      const int sys = match_ahead("SYSTEM", true);
      if (sys < 0) return Step::NeedInput;
      if (sys == 1) { for (int k = 0; k < 6; ++k) (void)in_.next();
                      state_ = TokState::AfterDoctypeSystemKeyword; return Step::Continue; }
      std::get<DoctypeToken>(*current_).force_quirks = true;
      state_ = TokState::BogusDoctype;
      return Step::Continue;
    }

    case TokState::AfterDoctypePublicKeyword:
    case TokState::BeforeDoctypePublicIdentifier:
    case TokState::AfterDoctypeSystemKeyword:
    case TokState::BeforeDoctypeSystemIdentifier: {
      const bool publique = (state_ == TokState::AfterDoctypePublicKeyword ||
                             state_ == TokState::BeforeDoctypePublicIdentifier);
      DoctypeToken& d = std::get<DoctypeToken>(*current_);
      if (eof) { d.force_quirks = true; finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next();
                   state_ = publique ? TokState::BeforeDoctypePublicIdentifier
                                     : TokState::BeforeDoctypeSystemIdentifier;
                   return Step::Continue; }
      if (c == '"' || c == '\'') {
        (void)in_.next();
        if (publique) { d.has_public_id = true;
                        state_ = (c == '"') ? TokState::DoctypePublicIdentifierDoubleQuoted
                                            : TokState::DoctypePublicIdentifierSingleQuoted; }
        else { d.has_system_id = true;
               state_ = (c == '"') ? TokState::DoctypeSystemIdentifierDoubleQuoted
                                   : TokState::DoctypeSystemIdentifierSingleQuoted; }
        return Step::Continue;
      }
      if (c == '>') { (void)in_.next(); d.force_quirks = true; finish_tag();
                      state_ = TokState::Data; return Step::Continue; }
      d.force_quirks = true;
      state_ = TokState::BogusDoctype;
      return Step::Continue;
    }

    case TokState::DoctypePublicIdentifierDoubleQuoted:
    case TokState::DoctypePublicIdentifierSingleQuoted:
    case TokState::DoctypeSystemIdentifierDoubleQuoted:
    case TokState::DoctypeSystemIdentifierSingleQuoted: {
      const bool publique = (state_ == TokState::DoctypePublicIdentifierDoubleQuoted ||
                             state_ == TokState::DoctypePublicIdentifierSingleQuoted);
      const char q = (state_ == TokState::DoctypePublicIdentifierDoubleQuoted ||
                      state_ == TokState::DoctypeSystemIdentifierDoubleQuoted) ? '"' : '\'';
      DoctypeToken& d = std::get<DoctypeToken>(*current_);
      if (eof) { d.force_quirks = true; finish_tag(); emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      if (c == q) { state_ = publique ? TokState::AfterDoctypePublicIdentifier
                                      : TokState::AfterDoctypeSystemIdentifier;
                    return Step::Continue; }
      if (c == '>') { d.force_quirks = true; finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      std::string& cible = publique ? d.public_id : d.system_id;
      cible += (c == 0) ? "\xEF\xBF\xBD" : std::string(1, static_cast<char>(c));
      return Step::Continue;
    }

    case TokState::AfterDoctypePublicIdentifier:
    case TokState::BetweenDoctypePublicAndSystemIdentifiers:
    case TokState::AfterDoctypeSystemIdentifier: {
      DoctypeToken& d = std::get<DoctypeToken>(*current_);
      if (eof) { d.force_quirks = true; finish_tag(); emit(EofToken{}); return Step::Continue; }
      if (ws(c)) { (void)in_.next();
                   if (state_ == TokState::AfterDoctypePublicIdentifier) {
                     state_ = TokState::BetweenDoctypePublicAndSystemIdentifiers;
                   }
                   return Step::Continue; }
      if (c == '>') { (void)in_.next(); finish_tag(); state_ = TokState::Data;
                      return Step::Continue; }
      if (state_ != TokState::AfterDoctypeSystemIdentifier && (c == '"' || c == '\'')) {
        (void)in_.next();
        d.has_system_id = true;
        state_ = (c == '"') ? TokState::DoctypeSystemIdentifierDoubleQuoted
                            : TokState::DoctypeSystemIdentifierSingleQuoted;
        return Step::Continue;
      }
      if (state_ != TokState::AfterDoctypeSystemIdentifier) d.force_quirks = true;
      state_ = TokState::BogusDoctype;
      return Step::Continue;
    }

    case TokState::BogusDoctype:
      if (eof) { finish_tag(); emit(EofToken{}); return Step::Continue; }
      (void)in_.next();
      if (c == '>') { finish_tag(); state_ = TokState::Data; return Step::Continue; }
      return Step::Continue;

    // ------------------------------------------ références de caractères
    case TokState::CharacterReference:
      if (!eof && alnum(c)) { state_ = TokState::NamedCharacterReference;
                              return Step::Continue; }
      if (!eof && c == '#') { (void)in_.next(); temp_ += '#'; char_ref_code_ = 0;
                              state_ = TokState::NumericCharacterReference;
                              return Step::Continue; }
      if (in_attribute_return_state()) attr_value() += temp_;
      else emit_literal(temp_, char_ref_start_);
      temp_.clear();
      state_ = return_state_;
      return Step::Continue;

    case TokState::NamedCharacterReference: {
      // LA RÈGLE DU PLUS LONG PRÉFIXE. `&notit;` rend « ¬it; » -- la référence
      // `&not` SANS point-virgule gagne, et c'est la norme. Un tokeniseur qui
      // exige le point-virgule casse des pages réelles ; un qui l'ignore casse
      // `&lang;` vs `&lang`. LES DEUX, et ce sont deux cas.
      const std::string_view nom(temp_.data() + 1, temp_.size() - 1);
      if (!eof && (alnum(c) || c == ';') && nom.size() < entities::kMaxNameBytes) {
        std::string essai(nom);
        essai += static_cast<char>(c);
        if (entities::has_prefix(essai)) { (void)in_.next(); temp_ += static_cast<char>(c);
                                           return Step::Continue; }
      } else if (!eof && (alnum(c) || c == ';')) {
        // nom déjà au maximum : plus aucune entrée ne peut être plus longue
      } else if (eof && !in_.closed()) {
        return Step::NeedInput;
      }
      // Le plus long préfixe RÉELLEMENT présent dans la table.
      size_t garde = 0;
      const entities::Entry* trouve = nullptr;
      for (size_t k = 1; k <= nom.size(); ++k) {
        if (const entities::Entry* e = entities::find(nom.substr(0, k))) { trouve = e; garde = k; }
      }
      if (trouve == nullptr) { state_ = TokState::AmbiguousAmpersand; return Step::Continue; }
      const size_t consomme = 1 + garde;                    // '&' + le nom retenu
      const std::string queue = temp_.substr(consomme);     // ce qui dépasse
      if (in_attribute_return_state()) {
        // ⚠️ LA SEULE DIFFÉRENCE DE LA NORME ENTRE TEXTE ET ATTRIBUT, et elle
        // existe pour les URL héritées : sans point-virgule, si le caractère
        // suivant est `=` ou un alphanumérique, la référence N'EST PAS résolue.
        const bool avec_pv = (temp_[consomme - 1] == ';');
        const int suivant = queue.empty() ? in_.peek() : static_cast<unsigned char>(queue[0]);
        if (!avec_pv && suivant >= 0 && (suivant == '=' || alnum(suivant))) {
          attr_value() += temp_;
        } else {
          std::string u;
          // (append_utf8 est le même que celui de web/text, dupliqué ici ?
          //  NON : il est privé à ce fichier, six lignes, et l'exposer depuis
          //  web/text ferait de `Decoder` un utilitaire d'encodage, ce qu'il
          //  n'est pas. C'est la DONNÉE qui ne doit pas être dupliquée.)
          append_utf8(u, trouve->a);
          if (trouve->b != 0) append_utf8(u, trouve->b);
          attr_value() += u + queue;
        }
      } else {
        emit_resolved(trouve->a, trouve->b, char_ref_start_, char_ref_start_ + consomme);
        if (!queue.empty()) emit_literal(queue, char_ref_start_ + consomme);
      }
      temp_.clear();
      state_ = return_state_;
      return Step::Continue;
    }

    case TokState::AmbiguousAmpersand:
      if (!eof && alnum(c)) { (void)in_.next(); temp_ += static_cast<char>(c);
                              return Step::Continue; }
      if (!eof && c == ';') { (void)in_.next(); temp_ += ';'; }
      if (in_attribute_return_state()) attr_value() += temp_;
      else emit_literal(temp_, char_ref_start_);
      temp_.clear();
      state_ = return_state_;
      return Step::Continue;

    case TokState::NumericCharacterReference:
      if (!eof && (c == 'x' || c == 'X')) { (void)in_.next(); temp_ += static_cast<char>(c);
                                            state_ = TokState::HexadecimalCharacterReferenceStart;
                                            return Step::Continue; }
      state_ = TokState::DecimalCharacterReferenceStart;
      return Step::Continue;

    case TokState::HexadecimalCharacterReferenceStart:
    case TokState::DecimalCharacterReferenceStart: {
      const bool hex = (state_ == TokState::HexadecimalCharacterReferenceStart);
      const bool chiffre = !eof && (hex ? std::isxdigit(c) != 0 : (c >= '0' && c <= '9'));
      if (chiffre) { state_ = hex ? TokState::HexadecimalCharacterReference
                                  : TokState::DecimalCharacterReference;
                     return Step::Continue; }
      if (in_attribute_return_state()) attr_value() += temp_;
      else emit_literal(temp_, char_ref_start_);
      temp_.clear();
      state_ = return_state_;
      return Step::Continue;
    }

    case TokState::HexadecimalCharacterReference:
    case TokState::DecimalCharacterReference: {
      const bool hex = (state_ == TokState::HexadecimalCharacterReference);
      if (!eof) {
        const bool chiffre = hex ? std::isxdigit(c) != 0 : (c >= '0' && c <= '9');
        if (chiffre) {
          (void)in_.next();
          temp_ += static_cast<char>(c);
          const char32_t v = static_cast<char32_t>(
              (c >= '0' && c <= '9') ? c - '0' : (bas(c) - 'a' + 10));
          // BORNÉ : au-delà de 0x110000 la valeur est de toute façon remplacée,
          // et laisser un uint32 déborder ferait dépendre le résultat de l'UB.
          if (char_ref_code_ < 0x200000) char_ref_code_ = char_ref_code_ * (hex ? 16 : 10) + v;
          return Step::Continue;
        }
        if (c == ';') { (void)in_.next(); temp_ += ';'; }
      }
      state_ = TokState::NumericCharacterReferenceEnd;
      return Step::Continue;
    }

    case TokState::NumericCharacterReferenceEnd: {
      char32_t cp = char_ref_code_;
      if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        cp = kFffd;
      } else if (cp >= 0x80 && cp <= 0x9F) {
        // ⚠️ LA MÊME TABLE QUE web/text, APPELÉE ET NON RECOPIÉE. La norme HTML
        // exige exactement le remplacement de windows-1252 pour la plage C1 :
        // `&#128;` rend U+20AC. Deux tables auraient divergé, et rien ne
        // l'aurait signalé -- l'arête web/html -> web/text est autorisée (§4.2).
        cp = text::windows1252_high(static_cast<uint8_t>(cp));
      }
      const size_t fin = in_.pos();
      if (in_attribute_return_state()) {
        std::string u;
        append_utf8(u, cp);
        attr_value() += u;
      } else {
        emit_resolved(cp, 0, char_ref_start_, fin);
      }
      temp_.clear();
      char_ref_code_ = 0;
      state_ = return_state_;
      return Step::Continue;
    }
  }
  return Step::Continue;   // -Wswitch garantit que toutes les branches sont là
}
```

**3e — `src/web/engine/html_page.hpp` : `kFeedSlice`, une fois le tableau lu**

```cpp
  // LA TRANCHE D'ALIMENTATION DE L'ANALYSEUR (§7.6).
  //
  // ⚠️ CHERCHER LE PLUS PETIT ACCEPTABLE, PAS LE PLUS GRAND, et l'argument de
  // kScanChunk = 4096 (page.cpp:79) NE SE TRANSPORTE PAS : kScanChunk borne un
  // BALAYAGE D'INDICES, kFeedSlice borne une FRONTIÈRE DE REPRISE, et sa valeur
  // décide de ce que la PRODUCTION exerce. À 4096, une fixture de 300 octets ne
  // traverse AUCUNE reprise au milieu d'un nom d'attribut ; à 256 ou 512,
  // chaque page ordinaire en traverse plusieurs.
  //
  // MESURÉ, protocole de Loader::kMaxFileBytes : dix passes, quatre formes de
  // 1 Mio, minimum ET maximum rapportés SÉPARÉMENT, plus le pire intervalle
  // entre deux consultations d'Interrupt. Rejouable :
  //     TERMOS_MESURE_FEEDSLICE=1 ./build-release/termos_tests web_html_feedslice
  //
  //   forme                              tranche   total ms      pire interv. ms
  //   ---------------------------------------------------------------------------
  //   (LE TABLEAU IMPRIMÉ PAR LA MESURE, RECOPIÉ ICI, LIGNE POUR LIGNE)
  //   ---------------------------------------------------------------------------
  //
  // RÈGLE DE CHOIX, ÉCRITE AVANT DE REGARDER LES CHIFFRES pour qu'elle ne soit
  // pas taillée sur eux : la PLUS PETITE tranche dont (a) le MAXIMUM de temps
  // total reste à moins de 5 % du maximum de la tranche « un bloc », sur les
  // QUATRE formes, et (b) le MAXIMUM de pire intervalle reste sous les 100 ms
  // du §14.3 du maître. Un budget se juge sur le maximum.
  static constexpr size_t kFeedSlice = /* la valeur que le tableau désigne */;
```

- [ ] **Étape 4 : les relancer, constater le succès, PUIS mesurer**

```bash
curl -sS -o /var/tmp/entities.json https://html.spec.whatwg.org/entities.json
python3 tools/vecteurs.py --entites /var/tmp/entities.json src/web/html/entities.hpp
cmake --build build-release -j"$(nproc)" \
  && ./build-release/termos_tests web_html_ \
  && ./build-release/termos_tests web_
cmake --build build-debug -j"$(nproc)" && ./build-debug/termos_tests web_
TERMOS_FUZZ_ITERS=1000000 ./build-release/termos_tests web_html_fuzz_
nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep web   # doit être VIDE
python3 tools/couches.py --strict && python3 tools/couches.py --essai
python3 tools/atteignabilite.py     # les orphelines n° 10 et 11 doivent RESSORTIR
```

Puis la mesure, **en premier plan, redirigée vers un fichier** — 🔴 **jamais `&`, `nohup` ni
`disown` : trois implémenteurs l'ont fait au jalon 1, l'un a laissé `src/` muté en pleine
campagne** :

```bash
TERMOS_MESURE_FEEDSLICE=1 ./build-release/termos_tests web_html_feedslice_measurement \
  > /var/tmp/feedslice.log 2>&1
cat /var/tmp/feedslice.log
```

Puis, **et seulement puis** : recopier le tableau dans le commentaire de `kFeedSlice`, y poser
la valeur que la règle de choix désigne, recompiler, relancer `web_html_`, et **écrire la
mesure dans le rapport de tâche** — minimum et maximum **séparés**, jamais une moyenne.

⚠️ **Ne pas graver un chiffre qu'on n'a pas mesuré.** Le premier relevé de `kMaxFileBytes` avait
inscrit « 230,0 ms » comme un fait alors que c'était du bruit, et la question ouverte n° 1 du
§18 existe précisément pour que `512` ne devienne pas un fait par répétition.

⚠️ **Les gardes de cette tâche, et comment chacune est discriminée** :

| Garde | Le cas qui tombe si on la retire |
|---|---|
| Le `-1` de `match_ahead()` (le `closed()`) | `web_html_tokenizer_a_markup_declaration_split_by_a_slice_waits_for_more`, et O1 sur toute forme du corpus qui porte `<!--` ou `<!DOCTYPE` |
| `e.name == appropriate_end_tag_` | `web_html_tokenizer_rawtext_keeps_a_foreign_tag_as_text` : `</styl>` ferme l'élément |
| `if (!avec_pv && (suivant == '=' \|\| alnum(suivant)))` | `web_html_entities_in_an_attribute_follow_the_attribute_rule` : `c=x&amp=y` devient `x&=y` |
| La boucle du plus long préfixe | `web_html_entities_the_longest_prefix_wins_and_notit_is_the_trap` : `&notit;` sort tel quel |
| `cp >= 0x80 && cp <= 0x9F` | `web_html_tokenizer_numeric_references_take_their_five_fixups` : `&#128;` rend U+0080 |
| `if (char_ref_code_ < 0x200000)` | **AUCUN cas ne tombe, et c'est déclaré** : au-delà de 0x10FFFF le résultat est U+FFFD de toute façon, donc la borne ne change **aucune sortie observable** — elle empêche un débordement d'entier non signé (défini, mais qui ferait dépendre le chemin du hasard). Garde **non discriminée**, déclarée telle plutôt que couverte par un test complaisant. UBSan ne la couvre pas non plus : `char32_t` ne piège pas au débordement |
| `if (!deja)` dans `finish_tag()` | `web_html_tokenizer_a_duplicate_attribute_keeps_the_first` |
| `in.poll(); if (in.stopped())` avant la consommation | `web_html_tokenizer_an_interruption_leaves_the_state_resumable` : un `Interrupted` rendu APRÈS `in_.next()` perd l'octet, et O1 le voit sur chaque forme |

⚠️ **Ce que la couverture de cette tâche ne prouve toujours pas.** `ScriptDataEndTagName` a un
appelant de production dès qu'une page porte un `<script>`, mais **la suspension** n'en a pas
encore : `TreeBuilder` ne rend `Action::RunScript` qu'à la **tâche 9**. Les six états du double
échappement sont donc exercés par les **cas et le fuzz**, pas par un chemin d'appel du moteur.
Dit ici parce que le vert de `web_html_` pourrait le laisser croire.

- [ ] **Étape 5 : campagne de mutation, puis commiter**

```bash
cp tools/mutation.py /var/tmp/camp_t5.py
# FILES = ["src/web/html/tokenizer.cpp"]   (entities.hpp est GENERE et n'est que
# de la donnee : le muter mesurerait le convertisseur, pas le tokeniseur)
# FILTERS = ["web_html_"]
DRY=1 python3 /var/tmp/camp_t5.py
python3 -u /var/tmp/camp_t5.py > /var/tmp/camp_t5.log
```

⚠️ **La campagne ne compile qu'en Release**, donc elle ne verra **pas** les défauts de mémoire.
Les cas du tokeniseur doivent avoir tourné sous ASan/UBSan **avant** (`build-debug` ci-dessus),
et `attrs_[attr_index_]` est exactement le genre d'accès qu'un `Attribute*` membre aurait rendu
pendant sous ASan au premier `push_back` qui réalloue.

```bash
git add src/web/html/tokenizer.hpp src/web/html/tokenizer.cpp src/web/html/entities.hpp \
        src/web/engine/html_page.hpp tools/vecteurs.py \
        tests/html_oracles.hpp tests/test_web_html.cpp \
        tests/test_web_html_fuzz.cpp tests/test_web_html_bench.cpp \
  && git commit -m "feat(web/html): les 77 etats du tokeniseur, les 2231 entites, et kFeedSlice mesure"
```

---

## Tâche 6 : `TreeBuilder` complet — les six règles de récupération

**Contexte.** La tâche 2 a livré un `TreeBuilder` qui sait ouvrir un élément, y coller du texte
et le refermer sur la balise fermante correspondante — assez pour `<p>`, rien de plus. Un
document réel ne ressemble jamais à ça : il oublie `<html>`, il ferme `<li>` avec `<li>`, il
laisse traîner des `</div>` sans ouvrante, et il met un `<br>` là où un analyseur naïf ouvre un
élément que rien ne refermera. Cette tâche écrit **les six règles du §7.4, en entier**, et rien
d'autre : pas de modes d'insertion, pas d'algorithme d'adoption, pas de foster parenting.

⚠️ **Ce que cette tâche NE répare PAS, et il faut le lire comme une promesse non tenue.** Un
`<b>` mal imbriqué dans un `<i>` sortira mal imbriqué ; un `<td>` hors table sortira où il
tombe ; `<p>a<div>b</div>` imbriquera le `<div>` **dans** le `<p>` parce que la règle 3 ne
nomme que trois auto-fermetures. Les trois manques ont un jalon — **J5a** — et la liste
d'exclusion des vecteurs html5lib les nomme un par un. Le `TreeBuilder` est écrit pour être
**remplacé**, pas étendu : il ne parle au DOM que par `Mutation` et au tokeniseur que par
`set_content_mode()`.

⚠️ **Deux corrections de la spec, faites ici et pas découvertes plus tard.**

1. **`open_` porte le NOM, pas seulement la poignée.** Le §7.4 écrit
   `std::vector<dom::NodeId> open_;`. C'est inimplémentable : le §7.4 écrit aussi, deux
   paragraphes plus haut, que le constructeur d'arbre **reçoit une `Mutation`, PAS un
   `Document`** — il n'a donc **aucun lecteur du DOM** et ne peut pas relire `local_name()` d'un
   élément qu'il vient lui-même d'insérer. Les règles 3 et 4 sont toutes deux des recherches
   **par nom** dans la pile. Le membre devient
   `std::vector<OpenElement> open_;` avec `struct OpenElement { dom::NodeId id; std::string name; };`.
   C'est un membre **privé** d'un seul fichier : la correction est locale, et elle est écrite
   ici pour ne pas être redécouverte comme un manque au milieu de la tâche.
2. **Le retour à `ContentMode::Data` n'est PAS fait ici.** La norme le fait faire au
   **tokeniseur** : l'état *RCDATA end tag name* « switch to the data state and emit the current
   tag token » dès que la balise fermante appropriée est reconnue. La tâche 5 l'a livré. Le
   constructeur d'arbre ne bascule **que vers** Rcdata / Rawtext / ScriptData / Plaintext,
   jamais en arrière — écrire un `switch_to(Data)` ici produirait une seconde autorité sur le
   même état, et les deux divergeraient sur `<title>a<title>b`.

⚠️ **Ce que la tâche 3 a déjà posé, et ce que celle-ci complète.** Le redémarrage d'encodage
(§6) lit `parser_.tree_builder().discovered_encoding()` : la forme `<meta charset="…">` existe
donc déjà, c'est le minimum dont ce redémarrage avait besoin. Cette tâche livre le corps
**complet** de `note_encoding()` — la forme `http-equiv`, la règle du premier gagnant, et le
fait qu'une **étiquette inconnue ne consomme pas le tour** — et l'étape 3 en donne le texte
entier, à coller par-dessus, pour qu'un implémenteur qui ne trouverait rien n'ait rien à
deviner.

**Fichiers :**
- Modifier : `src/web/html/tree_builder.hpp` (les membres de la récupération, `note_encoding()`,
  `close_open()`, `switch_to()`, `OpenElement`)
- Modifier : `src/web/html/tree_builder.cpp` (le corps complet d'`accept()`)
- Modifier : `src/web/dom/document.hpp`, `src/web/dom/document.cpp`
  (`attr_names_for_tests()`, `force_quirks()`, le champ `doctype_force_quirks_`)
- Modifier : `src/web/dom/mutation.hpp`, `src/web/dom/mutation.cpp`
  (le **cinquième paramètre** de `create_doctype()`, et `alive()`)
- Créer : `tests/vectors/html5lib/j2-recuperation.dat`
- Créer : `tests/vectors/html5lib/PROVENANCE.txt`
- Créer : `tests/test_web_html5lib.cpp`
- Test : `tests/test_web_html.cpp` *(cases ajoutés)*, `tests/test_web_html5lib.cpp` *(créé)*

**Interfaces :**

- Consomme (tâche 2) :
  - `sshos::web::dom::Mutation::Mutation(Document&)`,
    `[[nodiscard]] NodeId create_element(std::string_view local_name, SourceSpan span)`,
    `create_text(std::string_view data, SourceSpan span)`,
    `create_comment(std::string_view data, SourceSpan span)`,
    `create_doctype(std::string_view name, std::string_view public_id, std::string_view system_id, SourceSpan span)`,
    `[[nodiscard]] bool insert_before(NodeId parent, NodeId child, NodeId before)`,
    `[[nodiscard]] bool set_attr(NodeId elem, std::string_view name, std::string_view value)`,
    `[[nodiscard]] bool append_data(NodeId text_node, std::string_view data, SourceSpan span)`
  - `sshos::web::dom::NodeId{uint32_t index, gen}`, `kNullNode`, `NodeKind`, `SourceSpan{begin,end}`
  - `sshos::web::dom::Document::root()`, `kind()`, `first_child()`, `next_sibling()`,
    `local_name()`, `data()`, `attr()`, `head()`, `body()`, `doctype()`
  - `sshos::web::html::TreeBuilder::TreeBuilder(dom::Mutation&, dom::NodeId document_root)`,
    `enum class Action : uint8_t { Continue, Stop }` — **deux** valeurs, pas quatre :
    `SwitchTokenizer` est produit par CETTE tâche, `RunScript` par la tâche 9
  - `[[nodiscard]] Action accept(const Token&)`
  - `sshos::web::html::HtmlParser::HtmlParser(dom::Mutation&, dom::NodeId)`, `append()`,
    `close()`, `[[nodiscard]] ParseStatus pump(Interrupt&)` — `ParseStatus` a **trois**
    valeurs ici (`Done`, `NeedInput`, `Interrupted`) : ni `AwaitingScript` ni
    `resume_after_script()` n'existent avant la tâche 9, et les nommer serait une erreur
    de compilation, pas un chemin mort
  - `[[nodiscard]] const TreeBuilder& tree_builder() const` *(tâche 3)*
- Consomme (tâche 5) : `Token = std::variant<DoctypeToken, StartTagToken, EndTagToken,
  CommentToken, CharacterToken, EofToken>`, `struct Attribute { std::string name, value; }`,
  `enum class ContentMode : uint8_t { Data, Rcdata, Rawtext, ScriptData, Plaintext }`
- Consomme (tâche 3) : `sshos::web::text::Encoding`,
  `[[nodiscard]] std::optional<Encoding> text::encoding_from_label(std::string_view)`
- Produit :
  - `TreeBuilder::Action::SwitchTokenizer` — la **troisième** valeur, avec son producteur
    (`switch_to()`) et ses deux lecteurs (`requested_mode()`, `requested_end_tag()`) :
  - `[[nodiscard]] ContentMode TreeBuilder::requested_mode() const`
  - `[[nodiscard]] std::string_view TreeBuilder::requested_end_tag() const`
  - `[[nodiscard]] std::optional<text::Encoding> TreeBuilder::discovered_encoding() const`
    *(corps complet : `charset`, `http-equiv`, premier gagnant, **au-delà de `kSniffBytes`
    seulement**)*
  - `void TreeBuilder::revalidate_open_elements()` — ⚠️ **ELLE NAÎT ICI, ET NULLE PART
    AILLEURS.** La tâche 2 la renvoyait à la tâche 3, la tâche 3 la refuse avec raison (son
    `restart_with()` construit un analyseur neuf, dont la pile est vide), et la tâche 9
    l'appelle : sans producteur nommé le cercle se refermait et
    `HtmlParser::resume_after_script()` **ne compilait pas**. Elle vit ici parce que c'est la
    tâche qui possède `open_` et ses invariants, et parce que c'est **avant** son unique
    appelant. §7.4, §8.4 et §15.1 n° 8.
  - `[[nodiscard]] size_t TreeBuilder::open_elements_for_tests() const`
  - `[[nodiscard]] bool dom::Mutation::alive(NodeId n) const`
  - `[[nodiscard]] NodeId dom::Mutation::create_doctype(std::string_view name,
    std::string_view public_id, std::string_view system_id, **bool force_quirks**,
    SourceSpan span)` — le cinquième paramètre
  - `[[nodiscard]] bool dom::Document::force_quirks() const`
  - `[[nodiscard]] std::vector<std::string_view> dom::Document::attr_names_for_tests(NodeId) const`
  - le comportement des six règles, tel que le fichier de vecteurs le fige
  - `tests/vectors/html5lib/j2-recuperation.dat` (25 cas, dont **3 exclus nommés**)

⚠️ **DEUX DIVERGENCES DE PLUS AVEC LA SPEC, DÉCLARÉES ICI COMME LES DEUX PREMIÈRES.**

3. **`Mutation` gagne un lecteur : `[[nodiscard]] bool alive(NodeId) const`.** Le §8.3 n'en
   liste aucun. Il en faut un, et pour une raison mécanique : `revalidate_open_elements()`
   doit dépiler les poignées **mortes**, et le `TreeBuilder` **ne tient pas de `Document`** —
   le §7.4 le lui interdit, c'est ce qui rend « web/dom ne connaît pas web/html »
   structurel. Une ligne, `{ return doc_.alive(n); }`, **un seul appelant**, nommé sur place.
   L'alternative — passer un `const Document&` au constructeur du `TreeBuilder` — changerait
   une des 89 signatures de la spec ; celle-ci n'en change aucune et n'élargit pas d'un octet
   la surface de `Document`. Ce n'est pas un **verbe** : la promesse « Mutation est la seule
   porte d'**écriture** » tient telle quelle.
4. **`Mutation::create_doctype()` prend un cinquième paramètre, `bool force_quirks`.** Le
   §8.3 en écrit quatre. Mais le §15.1 n° 11 est catégorique — « **`Document` DOIT exposer
   leurs accesseurs**, sinon c'est de la mémoire en écriture seule, un défaut pire qu'une
   méthode sans appelant » — et le tokeniseur **produit** `DoctypeToken::force_quirks`
   (tâche 5, sept transitions). Sans ce paramètre, **aucun verbe de la porte ne peut
   l'écrire** : l'accesseur serait un lecteur de mémoire que rien ne remplit, ce qui est
   pire que les deux défauts que le §15.1 oppose. Le paramètre a **un seul site d'appel** —
   `TreeBuilder::on(const DoctypeToken&)`, ci-dessous — et c'est le plus petit changement qui
   ferme le trou.

---

- [ ] **Étape 1 : écrire le test qui échoue**

Deux fichiers. D'abord les cas unitaires, dans `tests/test_web_html.cpp` — un par règle, plus
la découverte d'encodage. Les trois helpers en tête sont neufs ; le reste du fichier ne bouge
pas.

```cpp
// --- helpers ajoutés en tête de l'espace anonyme de tests/test_web_html.cpp ---

// LA SÉRIALISATION CANONIQUE, au format tree-construction de html5lib : « | »,
// deux espaces par niveau, les attributs TRIÉS PAR NOM.
//
// ⚠️ ELLE S'APPELLE `serialize_h5`, ET SURTOUT PAS `serialize_tree` : ce
// fichier en porte DÉJÀ une, posée par la tâche 2, au format à parenthèses
// (`#document(<html>(<head>()<body>(<p>("a"))))`), et huit cas s'y appuient.
// Deux fonctions homonymes d'arités différentes formeraient une SURCHARGE, qui
// compile et qui rend illisible laquelle des deux un cas appelle.
//
// ⚠️ LE TRI N'EST PAS UN AVEU. L'ordre de document des attributs reste dans le
// DOM (§8.2, `attrs` est un vector), il n'est simplement pas ce que CE format
// compare : le format amont trie, et un comparateur qui ne trierait pas
// rejetterait des milliers de cas amont pour rien. L'ordre de document est
// couvert ailleurs, par web_dom_attributes_keep_their_document_order.
//
// ⚠️ L'ORDRE DE DÉFINITION EST CHARGE-PORTANT : `parse_to_tree()` appelle
// `serialize_h5()`, qui appelle `serialize_node_h5()`. En C++, à portée
// d'espace de noms, un nom doit être déclaré avant d'être utilisé -- d'où la
// déclaration anticipée, puis les deux corps, puis le pilote.
void serialize_node_h5(const dom::Document& doc, dom::NodeId n, int depth, std::string& out);

std::string serialize_h5(const dom::Document& doc) {
  std::string out;
  for (std::optional<dom::NodeId> c = doc.first_child(doc.root()); c;
       c = doc.next_sibling(*c)) {
    serialize_node_h5(doc, *c, 1, out);
  }
  return out;
}

void serialize_node_h5(const dom::Document& doc, dom::NodeId n, int depth, std::string& out) {
  const std::optional<dom::NodeKind> k = doc.kind(n);
  if (!k) return;
  const std::string pad(static_cast<size_t>(depth) * 2, ' ');
  switch (*k) {
    case dom::NodeKind::Element: {
      out += "| " + pad + "<" + std::string(*doc.local_name(n)) + ">\n";
      std::vector<std::string_view> names = doc.attr_names_for_tests(n);
      std::sort(names.begin(), names.end());
      for (std::string_view a : names) {
        out += "| " + pad + "  " + std::string(a) + "=\"" +
               std::string(*doc.attr(n, a)) + "\"\n";
      }
      break;
    }
    case dom::NodeKind::Text:
      out += "| " + pad + "\"" + std::string(*doc.data(n)) + "\"\n";
      break;
    case dom::NodeKind::Comment:
      out += "| " + pad + "<!-- " + std::string(*doc.data(n)) + " -->\n";
      break;
    case dom::NodeKind::DocumentType:
      out += "| " + pad + "<!DOCTYPE " + std::string(*doc.local_name(n)) + ">\n";
      break;
    case dom::NodeKind::Document:
      break;
  }
  for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
    serialize_node_h5(doc, *c, depth + 1, out);
  }
}

// Analyse `src` EN ENTIER et rend l'arbre sérialisé au format html5lib.
// ⚠️ `Document` n'est ni copiable ni déplaçable (document.hpp) : ce helper ne
// peut pas en RENDRE un, il rend la sérialisation.
//
// ⚠️ DEUX ISSUES SEULEMENT, et c'est ce que `ParseStatus` permet à cette
// tâche : le document est alimenté EN ENTIER puis CLOS, donc `NeedInput` ne
// peut plus revenir, et l'Interrupt est libre. `ParseStatus::AwaitingScript`
// n'existe PAS encore -- il naît à la tâche 9, avec `Action::RunScript` qui le
// produit -- et l'écrire ici serait une erreur de compilation. ⚠️ **LA TÂCHE 9
// DOIT REVENIR SUR CE HELPER** et y ajouter sa branche : sans elle, un
// document à `<script>` fait tourner cette boucle pour toujours.
std::string parse_to_tree(std::string_view src) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  p.append(src);
  p.close();
  Interrupt none;
  CHECK(p.pump(none) == html::ParseStatus::Done);
  return serialize_h5(doc);
}
```

```cpp
// RÈGLE 1 -- les trois synthèses. C'est elle qui donne à Document::body() une
// valeur TOUJOURS définie, donc au mode lecture un point de départ.
TEST(web_html_tree_synthesises_html_head_and_body) {
  CHECK_EQ(parse_to_tree("hello"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"
                       "|     \"hello\"\n"));

  // Un élément de <head> N'OUVRE PAS <body> ; le texte qui suit, si.
  CHECK_EQ(parse_to_tree("<title>t</title>hello"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|     <title>\n"
                       "|       \"t\"\n"
                       "|   <body>\n"
                       "|     \"hello\"\n"));

  // Les BLANCS avant <body> ne l'ouvrent pas, et ils sont jetés.
  CHECK_EQ(parse_to_tree("  \n<p>x"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"
                       "|     <p>\n"
                       "|       \"x\"\n"));

  // ET LE DOCUMENT VIDE : la règle 6 synthétise quand même les trois, sinon
  // Document::body() serait nul et ReadingModeBuilder::rebuild() n'aurait
  // aucun point de départ.
  CHECK_EQ(parse_to_tree(""),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"));
}

// RÈGLE 2 -- les quatorze éléments vides n'ouvrent JAMAIS, et le `/` est ignoré.
TEST(web_html_tree_a_void_element_never_opens) {
  CHECK_EQ(parse_to_tree("<p>a<br>b"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"
                       "|     <p>\n"
                       "|       \"a\"\n"
                       "|       <br>\n"
                       "|       \"b\"\n"));

  // Le `/` final d'un <hr/> est ignoré -- et <hr> ne se referme pas non plus
  // sur la balise fermante d'un autre élément.
  CHECK_EQ(parse_to_tree("<hr/>"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"
                       "|     <hr>\n"));

  // ET LE `/` SUR UN ÉLÉMENT NON VIDE EST IGNORÉ AUSSI : <div/> ouvre.
  CHECK_EQ(parse_to_tree("<div/>a</div>b"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"
                       "|     <div>\n"
                       "|       \"a\"\n"
                       "|     \"b\"\n"));
}

// RÈGLE 3 -- les TROIS auto-fermetures, et la borne de portée qui sauve les
// listes imbriquées.
TEST(web_html_tree_the_three_auto_closures) {
  CHECK_EQ(parse_to_tree("<p>One<p>Two"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <p>\n|       \"One\"\n"
                       "|     <p>\n|       \"Two\"\n"));

  CHECK_EQ(parse_to_tree("<ul><li>a<li>b</ul>"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <ul>\n"
                       "|       <li>\n|         \"a\"\n"
                       "|       <li>\n|         \"b\"\n"));

  CHECK_EQ(parse_to_tree("<h1>a<h2>b"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <h1>\n|       \"a\"\n"
                       "|     <h2>\n|       \"b\"\n"));

  // ⚠️ LA BORNE DE PORTÉE, ET C'EST ELLE QUI DÉCIDE DU MODE LECTURE : un <li>
  // ouvert dans une liste IMBRIQUÉE ne doit PAS fermer le <li> du dessus,
  // sinon la liste extérieure se referme au premier élément de l'intérieure et
  // toute la suite du document remonte d'un niveau.
  CHECK_EQ(parse_to_tree("<ul><li>a<ul><li>b"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <ul>\n"
                       "|       <li>\n|         \"a\"\n"
                       "|         <ul>\n"
                       "|           <li>\n|             \"b\"\n"));

  // </p> SANS <p> OUVERT CRÉE UN <p> VIDE -- c'est la norme, et c'est ce que
  // font tous les navigateurs.
  CHECK_EQ(parse_to_tree("</p>"),
           std::string("| <html>\n|   <head>\n|   <body>\n|     <p>\n"));
}

// RÈGLE 4 -- la fermante sans ouvrante est jetée SANS BRUIT ; la fermante qui
// correspond plus bas dépile jusqu'à elle INCLUS.
TEST(web_html_tree_end_tags_are_dropped_or_pop_through) {
  CHECK_EQ(parse_to_tree("<p>a</div>b"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <p>\n|       \"ab\"\n"));

  CHECK_EQ(parse_to_tree("</b>x"),
           std::string("| <html>\n|   <head>\n|   <body>\n|     \"x\"\n"));

  // </div> ferme AUSSI le <span> resté ouvert au-dessus de lui.
  CHECK_EQ(parse_to_tree("<div><span>x</div>y"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <div>\n|       <span>\n|         \"x\"\n"
                       "|     \"y\"\n"));
}

// RÈGLE 5 -- l'élément inconnu est un conteneur générique, ses enfants
// s'imbriquent normalement.
TEST(web_html_tree_an_unknown_element_is_a_generic_container) {
  CHECK_EQ(parse_to_tree("<foo>a<bar>b</bar></foo>c"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <foo>\n|       \"a\"\n"
                       "|       <bar>\n|         \"b\"\n"
                       "|     \"c\"\n"));
}

// RÈGLE 6 -- EOF dépile tout et NE JETTE AUCUN NŒUD.
TEST(web_html_tree_eof_unwinds_without_dropping_a_node) {
  CHECK_EQ(parse_to_tree("<div><p>a"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <div>\n|       <p>\n|         \"a\"\n"));
}

// LE DOCTYPE, LES COMMENTAIRES, ET LES ATTRIBUTS DÉDUPLIQUÉS.
TEST(web_html_tree_doctype_comment_and_attributes) {
  CHECK_EQ(parse_to_tree("<!DOCTYPE html><!-- c --><p id=\"a\" class=\"b\">x"),
           std::string("| <!DOCTYPE html>\n"
                       "| <!-- c -->\n"
                       "| <html>\n|   <head>\n|   <body>\n"
                       "|     <p>\n"
                       "|       class=\"b\"\n"
                       "|       id=\"a\"\n"
                       "|       \"x\"\n"));

  // LE PREMIER DOUBLON GAGNE -- règle WHATWG, appliquée par le tokeniseur.
  CHECK_EQ(parse_to_tree("<p id=\"a\" id=\"b\">x"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <p>\n|       id=\"a\"\n|       \"x\"\n"));
}

// LES CINQ MODES DE CONTENU, POSÉS PAR LE CONSTRUCTEUR D'ARBRE.
TEST(web_html_tree_switches_the_tokenizer_content_mode) {
  // RCDATA : le <b> intérieur est du TEXTE, pas un élément.
  CHECK_EQ(parse_to_tree("<title>a<b>c</title>"),
           std::string("| <html>\n|   <head>\n"
                       "|     <title>\n|       \"a<b>c\"\n"
                       "|   <body>\n"));

  // RAWTEXT : <style> reste dans <head>, et « z » ouvre <body>.
  CHECK_EQ(parse_to_tree("<style>x<y</style>z"),
           std::string("| <html>\n|   <head>\n"
                       "|     <style>\n|       \"x<y\"\n"
                       "|   <body>\n|     \"z\"\n"));
}

// discovered_encoding() -- LES DEUX FORMES, LE PREMIER GAGNANT, ET L'ÉTIQUETTE
// INCONNUE QUI NE CONSOMME PAS LE TOUR.
//
// ⚠️ TOUS LES <meta> DE CE CAS SONT POUSSÉS AU-DELÀ DE `kSniffBytes`, ET CE
// N'EST PAS UNE PRÉCAUTION : `discovered_encoding()` ne signale QUE le <meta>
// tardif (§6, et le contrat écrit dans tree_builder.hpp). Dans les 1024
// premiers octets, `text::decide()` l'a DÉJÀ lu et le décodeur est déjà le bon
// -- le signaler ferait redémarrer le moteur pour arriver au même encodage, une
// reconstruction complète de l'arbre pour rien, sur CHAQUE page ordinaire, qui
// porte justement son <meta> en tête. Une première rédaction de ce cas passait
// des fixtures nues (`found("<meta charset=\"windows-1252\">")`) : elles
// rendaient toutes `std::nullopt`, en contradiction directe avec
// `web_html_tree_builder_reports_only_a_late_meta_charset` (tâche 3).
TEST(web_html_tree_discovers_a_meta_charset) {
  // Du bourrage qui pousse ce qui suit derrière le pré-balayage.
  auto tardif = [](std::string_view suite) {
    std::string s = "<p>";
    s.append(text::kSniffBytes, 'x');
    s += "</p>";
    s.append(suite);
    return s;
  };
  auto found = [&](std::string_view suite) -> std::optional<text::Encoding> {
    dom::Document doc;
    dom::Mutation mut(doc);
    html::HtmlParser p(mut, doc.root());
    p.append(tardif(suite));
    p.close();
    Interrupt none;
    // Alimenté en entier puis clos, Interrupt libre : la seule issue est Done.
    // ⚠️ `AwaitingScript` n'existe pas avant la tâche 9 ; **LA TÂCHE 9 DOIT
    // REVENIR SUR CE HELPER**, comme sur `parse_to_tree()`.
    CHECK(p.pump(none) == html::ParseStatus::Done);
    return p.tree_builder().discovered_encoding();
  };

  CHECK(found("<meta charset=\"windows-1252\">") == text::Encoding::Windows1252);

  // La forme http-equiv, avec son paramètre noyé dans le type de média.
  CHECK(found("<meta http-equiv=\"Content-Type\" "
              "content=\"text/html; charset=iso-8859-1\">") == text::Encoding::Windows1252);

  // LE PREMIER GAGNE : le second <meta> ne l'écrase pas.
  CHECK(found("<meta charset=\"utf-8\"><meta charset=\"windows-1252\">") ==
        text::Encoding::Utf8);

  // ⚠️ MAIS UNE ÉTIQUETTE INCONNUE NE CONSOMME PAS LE TOUR : sinon un
  // <meta charset="unicode"> en tête d'une page latin-1 masquerait le vrai
  // <meta> qui suit, et la page sortirait en mojibake sur chaque accent.
  CHECK(found("<meta charset=\"chinois\"><meta charset=\"windows-1252\">") ==
        text::Encoding::Windows1252);

  CHECK(found("<p>rien</p>") == std::nullopt);
  // ET LE <meta> DU PRÉ-BALAYAGE NE SIGNALE RIEN, c'est l'autre moitié du
  // contrat -- celle que la tâche 3 a déjà épinglée.
  CHECK(found("") == std::nullopt);
}

// LA POIGNÉE MORTE DÉPILÉE -- revalidate_open_elements(), et son SEUL cas.
// ⚠️ ORPHELINE DÉCLARÉE N° 8 DU §15.1, ET ELLE NAÎT ICI. Son appelant de
// production est `HtmlParser::resume_after_script()`, TÂCHE 9 ; sa branche
// discriminante -- dépiler un nœud MORT -- n'a AUCUN producteur au J2, parce
// que seul un script peut retirer un élément que la pile tient encore. Ce cas
// la produit À LA MAIN, par la porte, ce qui est le seul moyen d'exercer la
// branche avant le J3. CE PARAGRAPHE DOIT ÊTRE RETIRÉ quand web/js arrive.
TEST(web_html_tree_revalidate_pops_the_dead_handles_only) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::TreeBuilder tb(mut, doc.root());

  // <html><body><div><span> : quatre éléments ouverts.
  for (const char* nom : {"html", "body", "div", "span"}) {
    html::StartTagToken t;
    t.name = nom;
    CHECK(tb.accept(html::Token{t}) == html::TreeBuilder::Action::Continue);
  }
  const size_t avant = tb.open_elements_for_tests();
  CHECK(avant >= 4);

  // Rien de mort : la pile ne bouge PAS. Sans cette moitié, une méthode qui
  // viderait tout passerait la seconde -- le test complaisant type.
  tb.revalidate_open_elements();
  CHECK_EQ(tb.open_elements_for_tests(), avant);

  // On tue le SOMMET par la porte, comme un script le fera au J3.
  const dom::NodeId div = *doc.first_child(doc.body());
  const dom::NodeId span = *doc.first_child(div);
  CHECK(mut.destroy(span));
  tb.revalidate_open_elements();
  CHECK_EQ(tb.open_elements_for_tests(), avant - 1);

  // ET ELLE S'ARRÊTE AU PREMIER VIVANT : `div` est encore là.
  tb.revalidate_open_elements();
  CHECK_EQ(tb.open_elements_for_tests(), avant - 1);
  CHECK(doc.alive(div));
}

// force_quirks -- POSÉ PAR LE TOKENISEUR, PORTÉ PAR LA PORTE, LU SUR LE
// DOCUMENT. ⚠️ §15.1 n° 11 : « Document DOIT exposer leurs accesseurs, sinon
// c'est de la mémoire en écriture seule ». Sans le cinquième paramètre de
// create_doctype(), AUCUN verbe de Mutation ne pouvait l'écrire.
TEST(web_html_tree_carries_the_force_quirks_flag_to_the_document) {
  {
    dom::Document doc;
    dom::Mutation mut(doc);
    html::HtmlParser p(mut, doc.root());
    p.append("<!DOCTYPE html><p>x");
    p.close();
    Interrupt none;
    CHECK(p.pump(none) == html::ParseStatus::Done);
    REQUIRE(doc.doctype().has_value());
    CHECK(!doc.force_quirks());
  }
  {
    // Un DOCTYPE SANS NOM force le mode quirks (tâche 5, état BeforeDoctypeName).
    dom::Document doc;
    dom::Mutation mut(doc);
    html::HtmlParser p(mut, doc.root());
    p.append("<!DOCTYPE><p>x");
    p.close();
    Interrupt none;
    CHECK(p.pump(none) == html::ParseStatus::Done);
    REQUIRE(doc.doctype().has_value());
    CHECK(doc.force_quirks());
  }
  {
    // AUCUN DOCTYPE : false, et c'est une DÉVIATION DÉCLARÉE. Un navigateur
    // conforme met une page sans DOCTYPE en quirks ; ce moteur rend `false`
    // parce que rien ne le lit avant le J4 et qu'inventer un `true` que
    // personne ne vérifie serait un fait affiché sans producteur. Le J4, avec
    // la cascade, tranche pour de bon.
    dom::Document doc;
    dom::Mutation mut(doc);
    html::HtmlParser p(mut, doc.root());
    p.append("<p>x");
    p.close();
    Interrupt none;
    CHECK(p.pump(none) == html::ParseStatus::Done);
    CHECK(!doc.doctype().has_value());
    CHECK(!doc.force_quirks());
  }
}
```

⚠️ **ET LE PILOTE NU DE LA TÂCHE 2 REVIENT ICI.** `build_tree()` (`tests/test_web_html.cpp`,
section 2.8) n'honorait que `Action::Stop`, parce qu'`Action` n'avait que deux valeurs. Elle en
a trois maintenant, et un pilote qui ignore `SwitchTokenizer` tokenise `<title>a<b>c</title>`
**autrement que `HtmlParser`** — deux autorités sur le même état, et les six cas de la
section 2.8 mentiraient sur ce que le moteur fait vraiment :

```cpp
    const TreeBuilder::Action a = tb.accept(t);
    if (a == TreeBuilder::Action::SwitchTokenizer) {
      tok.set_content_mode(tb.requested_mode(), tb.requested_end_tag());
    } else if (!arrete && a == TreeBuilder::Action::Stop) {
      arrete = true;
    }
```

Les six littéraux attendus de la section 2.8 sont **relus un par un** à l'étape 4 et
**inchangés** : la synthèse de `<html>`/`<head>`/`<body>`, le dépilement à EOF et le rejet
d'une fermante orpheline se comportent identiquement avant et après cette tâche. S'ils
bougent, c'est un défaut de cette tâche, pas un ajustement à faire.

Puis le fichier de vecteurs, **`tests/vectors/html5lib/j2-recuperation.dat`**. Format
tree-construction de html5lib, **déjà plat** : `#data`, `#errors`, `#document`, un bloc par cas
séparé par une ligne vide. La section `#errors` est **vide et le restera** — le §14.1 exclut
définitivement le canal des ~60 codes d'erreur d'analyse.

```
#data
hello
#errors
#document
| <html>
|   <head>
|   <body>
|     "hello"

#data
<title>t</title>hello
#errors
#document
| <html>
|   <head>
|     <title>
|       "t"
|   <body>
|     "hello"

#data
<!DOCTYPE html><p>x
#errors
#document
| <!DOCTYPE html>
| <html>
|   <head>
|   <body>
|     <p>
|       "x"

#data
<p>a<br>b
#errors
#document
| <html>
|   <head>
|   <body>
|     <p>
|       "a"
|       <br>
|       "b"

#data
<hr/>
#errors
#document
| <html>
|   <head>
|   <body>
|     <hr>

#data
<img src="x">y
#errors
#document
| <html>
|   <head>
|   <body>
|     <img>
|       src="x"
|     "y"

#data
<p>One<p>Two
#errors
#document
| <html>
|   <head>
|   <body>
|     <p>
|       "One"
|     <p>
|       "Two"

#data
<ul><li>a<li>b</ul>
#errors
#document
| <html>
|   <head>
|   <body>
|     <ul>
|       <li>
|         "a"
|       <li>
|         "b"

#data
<ul><li>a<ul><li>b
#errors
#document
| <html>
|   <head>
|   <body>
|     <ul>
|       <li>
|         "a"
|         <ul>
|           <li>
|             "b"

#data
<h1>a<h2>b
#errors
#document
| <html>
|   <head>
|   <body>
|     <h1>
|       "a"
|     <h2>
|       "b"

#data
</p>
#errors
#document
| <html>
|   <head>
|   <body>
|     <p>

#data
<p>a</div>b
#errors
#document
| <html>
|   <head>
|   <body>
|     <p>
|       "ab"

#data
</b>x
#errors
#document
| <html>
|   <head>
|   <body>
|     "x"

#data
<div><span>x</div>y
#errors
#document
| <html>
|   <head>
|   <body>
|     <div>
|       <span>
|         "x"
|     "y"

#data
<foo>a<bar>b</bar></foo>
#errors
#document
| <html>
|   <head>
|   <body>
|     <foo>
|       "a"
|       <bar>
|         "b"

#data
<p><custom-el>x</custom-el></p>
#errors
#document
| <html>
|   <head>
|   <body>
|     <p>
|       <custom-el>
|         "x"

#data
<div><p>a
#errors
#document
| <html>
|   <head>
|   <body>
|     <div>
|       <p>
|         "a"

#data
<p id="a" class="b">x
#errors
#document
| <html>
|   <head>
|   <body>
|     <p>
|       class="b"
|       id="a"
|       "x"

#data
<p id="a" id="b">x
#errors
#document
| <html>
|   <head>
|   <body>
|     <p>
|       id="a"
|       "x"

#data
<!-- c --><p>x
#errors
#document
| <!-- c -->
| <html>
|   <head>
|   <body>
|     <p>
|       "x"

#data
<title>a<b>c</title>
#errors
#document
| <html>
|   <head>
|     <title>
|       "a<b>c"
|   <body>

#data
<style>x<y</style>z
#errors
#document
| <html>
|   <head>
|     <style>
|       "x<y"
|   <body>
|     "z"

#data
<b><i>x</b>y
#errors
#document
| <html>
|   <head>
|   <body>
|     <b>
|       <i>
|         "x"
|     <i>
|       "y"

#data
<table>x</table>
#errors
#document
| <html>
|   <head>
|   <body>
|     "x"
|     <table>

#data
<svg><circle></svg>
#errors
#document
| <html>
|   <head>
|   <body>
|     <svg svg>
|       <svg circle>
```

⚠️ **Les trois derniers cas sont là POUR ÊTRE EXCLUS, et leur arbre attendu est celui d'un
navigateur conforme, pas celui de ce `TreeBuilder`.** C'est ce qui rend la liste d'exclusion
**discriminante** : la retirer les fait échouer immédiatement, et les trois échecs nomment
exactement les trois mécanismes du J5a.

**`tests/vectors/html5lib/PROVENANCE.txt`** — le format `.dat` n'a pas de syntaxe de
commentaire, donc la provenance vit à côté :

```
j2-recuperation.dat -- ECRIT DANS CE DEPOT le 27 aout 2026, pas importe.
  Il fige les six regles de recuperation du §7.4 de la spec du jalon 2, et les
  trois mecanismes que ce jalon N'A PAS (algorithme d'adoption, foster
  parenting, contenu etranger) sous la forme de trois cas EXCLUS NOMMES.

Les fichiers amont de html5lib-tests (tree-construction/tests*.dat) se posent
ICI, a plat, et s'ajoutent a kVectorFiles dans tests/test_web_html5lib.cpp
AVEC LEUR NOMBRE MINIMAL DE CAS EN DUR -- jamais sans, sinon un fichier absent
laisse la suite verte avec zero cas. Reporter alors leur commit amont et sa
date sous cette ligne.
```

Enfin, **`tests/test_web_html5lib.cpp`** :

```cpp
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/interrupt.hpp"
#include "web/html/parser.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

// TERMOS_VECTORS_DIR d'abord, __FILE__ ensuite -- exactement le raisonnement
// de tests/test_web_url.cpp:18-32 : __FILE__ est absolu et convient au
// développement, jamais à un binaire publié.
std::string vectors_dir() {
  if (const char* d = std::getenv("TERMOS_VECTORS_DIR")) {
    std::string p = d;
    if (!p.empty()) {
      if (p.back() != '/') p.push_back('/');
      return p + "html5lib/";
    }
  }
  std::string p = __FILE__;
  p.resize(p.rfind('/') + 1);
  return p + "vectors/html5lib/";
}

// ⚠️ UN N EN DUR PAR FICHIER, ET C'EST LA GARDE QUI COMPTE : un test piloté par
// fichier qui ne charge rien passe au vert avec ZÉRO cas (§16.2). Le compte
// est vérifié fichier par fichier, jamais en total : un total tolère qu'un
// fichier disparaisse tant qu'un autre grossit.
struct VectorFile { const char* name; size_t min_cases; };
inline constexpr VectorFile kVectorFiles[] = {
    {"j2-recuperation.dat", 25},
};

// LA LISTE D'EXCLUSION, NOMMÉE, AVEC SON JALON. Un cas exclu n'est pas un cas
// oublié : chaque entrée porte le mécanisme qui lui manque et le jalon qui le
// rouvrira (§14.2 de la spec).
struct Excluded { const char* data; const char* mecanisme; };
inline constexpr Excluded kExcluded[] = {
    {"<b><i>x</b>y",
     "algorithme d'adoption et liste des elements de mise en forme actifs -- J5a"},
    {"<table>x</table>", "foster parenting -- J5a"},
    {"<svg><circle></svg>", "contenu etranger, espaces de noms -- J5a"},
};

struct DatCase {
  std::string file;
  size_t line = 0;      // la ligne du `#data` -- L'IDENTITÉ pour rejouer un échec
  std::string data;
  std::string document;
};

bool is_section(std::string_view l) {
  return l == "#data" || l == "#errors" || l == "#new-errors" || l == "#document" ||
         l == "#document-fragment" || l == "#script-on" || l == "#script-off";
}

// Le `.dat` amont sépare deux cas par UNE ligne vide, qui appartient
// syntaxiquement à la section précédente. On la retire à la fermeture, et
// UNIQUEMENT la dernière : un `#data` peut légitimement contenir des lignes
// vides au milieu.
void strip_one_trailing_newline(std::string& s) {
  if (!s.empty() && s.back() == '\n') s.pop_back();
  if (!s.empty() && s.back() == '\n') s.pop_back();
  if (!s.empty()) s.push_back('\n');
}

std::vector<DatCase> load(const char* name) {
  std::vector<DatCase> out;
  std::ifstream in(vectors_dir() + name, std::ios::binary);
  std::string l;
  std::string section;
  DatCase cur;
  size_t lineno = 0;
  auto close_section = [&] {
    if (section == "#data") strip_one_trailing_newline(cur.data);
    if (section == "#document") strip_one_trailing_newline(cur.document);
  };
  while (std::getline(in, l)) {
    ++lineno;
    if (is_section(l)) {
      close_section();
      if (l == "#data") {
        if (!cur.data.empty() || !cur.document.empty()) out.push_back(cur);
        cur = DatCase{};
        cur.file = name;
        cur.line = lineno;
      }
      section = l;
      continue;
    }
    if (section == "#data") { cur.data += l; cur.data += '\n'; }
    else if (section == "#document") { cur.document += l; cur.document += '\n'; }
  }
  close_section();
  if (!cur.data.empty() || !cur.document.empty()) out.push_back(cur);
  return out;
}

}  // namespace

TEST(web_html5lib_tree_construction_vectors) {
  for (const VectorFile& vf : kVectorFiles) {
    const std::vector<DatCase> cases = load(vf.name);
    // LA GARDE DU §16.2 : sans elle, un fichier absent rend la suite verte.
    REQUIRE(cases.size() >= vf.min_cases);

    for (const DatCase& c : cases) {
      bool skip = false;
      for (const Excluded& e : kExcluded) {
        if (c.data == std::string(e.data) + "\n") skip = true;
      }
      if (skip) continue;
      const std::string got = parse_to_tree_h5(c.data);
      if (got != c.document) {
        th::fail(__FILE__, __LINE__,
                 std::string(c.file) + ":" + std::to_string(c.line) +
                     "\n       entree = " + th::show(c.data) +
                     "\n       obtenu =\n" + got + "       attendu =\n" + c.document);
      }
    }
  }
}

// ⚠️ L'ORPHELINE DE LA LISTE D'EXCLUSION, et elle est réelle : une clé qui ne
// correspond à AUCUN cas chargé n'exclut plus rien -- soit le cas a changé de
// nom en amont, soit il a disparu, et dans les deux situations la liste ment
// sur ce que le jalon ne fait pas. Le §15 exige un appelant pour une méthode ;
// une entrée d'exclusion a exactement le même besoin.
TEST(web_html5lib_every_exclusion_matched_a_case) {
  std::vector<DatCase> all;
  for (const VectorFile& vf : kVectorFiles) {
    const std::vector<DatCase> c = load(vf.name);
    all.insert(all.end(), c.begin(), c.end());
  }
  for (const Excluded& e : kExcluded) {
    size_t hits = 0;
    for (const DatCase& c : all) {
      if (c.data == std::string(e.data) + "\n") ++hits;
    }
    if (hits == 0) {
      th::fail(__FILE__, __LINE__,
               std::string("exclusion sans cas : ") + e.data + "  (" + e.mecanisme + ")");
    }
  }
}
```

⚠️ `parse_to_tree_h5()`, `serialize_h5()` et `serialize_node_h5()` sont **recopiés** dans ce
fichier depuis `tests/test_web_html.cpp` — le dépôt duplique déjà `EnvVarGuard` dans trois
fichiers de test pour la même raison : faire dépendre cinquante fichiers d'un en-tête commun
pour trente lignes coûte plus que la copie. La seule différence : `parse_to_tree_h5()` prend la
chaîne `#data` **telle quelle, retour à la ligne final compris**, là où `parse_to_tree()`
reçoit un `string_view` sans fin de ligne.

---

- [ ] **Étape 2 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html`

Attendu : **ÉCHEC DE COMPILATION** d'abord —
« `no member named 'attr_names_for_tests' in 'sshos::web::dom::Document'` » —, et c'est le bon
échec : le cas nomme la seule méthode que cette tâche ajoute au DOM. Une fois cette méthode
déclarée mais le `TreeBuilder` inchangé, les échecs attendus sont :

```
  FAIL tests/test_web_html.cpp:NNN  CHECK_EQ(parse_to_tree("hello"), std::string(...))
       obtenu = "| \"hello\"\n"
       attendu = "| <html>\n|   <head>\n|   <body>\n|     \"hello\"\n"
  FAIL tests/test_web_html.cpp:NNN  CHECK_EQ(parse_to_tree("<p>a<br>b"), ...)
       obtenu = ... <br> contenant "b" ...
  FAIL tests/test_web_html5lib.cpp:NNN  j2-recuperation.dat:1
```

⚠️ **Si `web_html5lib_tree_construction_vectors` passe du premier coup, le fichier de vecteurs
n'est pas trouvé** : `REQUIRE(cases.size() >= vf.min_cases)` doit échouer avant tout le reste.
Vérifier en lançant `TERMOS_VECTORS_DIR=/var/tmp/vide ./build-release/termos_tests web_html5lib`
— l'échec doit être `REQUIRE(cases.size() >= vf.min_cases)`, jamais un vert.

---

- [ ] **Étape 3 : l'implémentation minimale**

`src/web/dom/document.hpp`, la seule addition au DOM :

```cpp
  // LES NOMS D'ATTRIBUTS, DANS L'ORDRE DE DOCUMENT.
  //
  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN LECTEUR DE PRODUCTION, et
  // la convention du dépôt est massive (state_for_tests, layout_count_for_tests,
  // node_count_for_tests, propagation_steps_for_tests...). Le §8.4 range
  // `attrs()` parmi ce qui N'EST PAS ÉCRIT au J2 faute de lecteur ; son lecteur
  // de production est `element.attributes`, dans web/bind, au J3. Celui-ci
  // existe pour une raison distincte et bornée : SANS LUI, LA SÉRIALISATION
  // CANONIQUE DE LA FAMILLE html5lib NE PEUT PAS COMPARER LES ATTRIBUTS DU
  // TOUT, et des milliers de cas amont deviendraient des cas de structure
  // seule. Le suffixe fait aussi que le second passage de tools/balayage.py
  // le signalera le jour où plus aucun test ne l'appellera -- ce qu'un
  // `attr_names()` nu ne ferait pas.
  //
  // Contrat de durée de vie, celui du §8.2 : les vues sont valides jusqu'à la
  // prochaine mutation de CE nœud.
  [[nodiscard]] std::vector<std::string_view> attr_names_for_tests(NodeId n) const;
```

```cpp
  // LE DERNIER DES QUATRE ACCESSEURS DE DOCTYPE, et le §15.1 n° 11 l'exige en
  // toutes lettres : « Document DOIT exposer leurs accesseurs, sinon c'est de
  // la mémoire en écriture seule -- un défaut pire qu'une méthode sans
  // appelant ». Son ÉCRIVAIN est le cinquième paramètre de
  // Mutation::create_doctype(), ajouté par cette tâche ; son PRODUCTEUR est le
  // tokeniseur (DoctypeToken::force_quirks, sept transitions de la tâche 5).
  //
  // ⚠️ ORPHELINE DÉCLARÉE N° 11 DU §15.1 : son lecteur de production est le
  // MODE QUIRKS de la cascade, au J4. Elle est VÉRIFIÉE sans être lue -- par
  // web_html_tree_carries_the_force_quirks_flag_to_the_document et par l'oracle
  // naïf O4. CE PARAGRAPHE DOIT ÊTRE RETIRÉ le jour où web/css la lit.
  //
  // ⚠️ `false` QUAND IL N'Y A PAS DE DOCTYPE, et c'est une DÉVIATION DÉCLARÉE :
  // un navigateur conforme met alors la page en quirks. Rien ne le lit avant
  // le J4, et inventer un `true` que personne ne vérifie serait un fait
  // affiché sans producteur.
  [[nodiscard]] bool force_quirks() const { return doctype_force_quirks_; }
```

Et le champ, à côté des deux identifiants exotiques déjà posés par la tâche 2 — **sur le
Document et non dans le créneau**, pour la même raison qu'eux : un booléen par nœud pour un
nœud par document, ce serait 1 Mio au plafond `kMaxNodes`, pour rien.

```cpp
  std::string doctype_public_, doctype_system_;
  bool doctype_force_quirks_ = false;
```

```cpp
// src/web/dom/document.cpp
std::vector<std::string_view> Document::attr_names_for_tests(NodeId n) const {
  std::vector<std::string_view> out;
  if (!alive(n)) return out;
  const Slot& s = slots_[n.index];
  out.reserve(s.attrs.size());
  for (const Attr& a : s.attrs) out.push_back(a.name);
  return out;
}
```

`src/web/dom/mutation.hpp` / `.cpp`, les deux additions à la porte :

```cpp
  // ---- LE CINQUIÈME PARAMÈTRE, ET IL A UN SEUL SITE D'APPEL.
  // ⚠️ DIVERGENCE DÉCLARÉE avec le §8.3, qui en écrit quatre. Sans lui,
  // `DoctypeToken::force_quirks` -- produit par SEPT transitions du tokeniseur
  // (tâche 5) -- n'aurait aucun chemin jusqu'au DOM, et `Document::force_quirks()`
  // serait un lecteur de mémoire que rien ne remplit : le §15.1 n° 11 juge ça
  // pire qu'une méthode sans appelant. Un seul appelant :
  // TreeBuilder::on(const DoctypeToken&).
  [[nodiscard]] NodeId create_doctype(std::string_view name, std::string_view public_id,
                                      std::string_view system_id, bool force_quirks,
                                      SourceSpan span);

  // ---- LE SEUL LECTEUR DE LA PORTE, ET IL A UN SEUL APPELANT.
  // ⚠️ DIVERGENCE DÉCLARÉE avec le §8.3, qui n'en liste aucun.
  // `TreeBuilder::revalidate_open_elements()` doit dépiler les poignées MORTES,
  // et le constructeur d'arbre NE TIENT PAS DE `Document` -- le §7.4 le lui
  // interdit, c'est ce qui rend « web/dom ne connaît pas web/html » structurel.
  // Une ligne, un appelant, nommé ici. Ce n'est PAS un verbe : la promesse
  // « Mutation est la seule porte d'ÉCRITURE » tient telle quelle.
  [[nodiscard]] bool alive(NodeId n) const { return doc_.alive(n); }
```

```cpp
// src/web/dom/mutation.cpp -- create_doctype() range le drapeau à côté des deux
// identifiants exotiques, sous la MÊME règle « le premier posé gagne ».
  if (!doc_.alive(doc_.doctype_)) {
    doc_.doctype_ = n;
    doc_.doctype_public_.assign(public_id);
    doc_.doctype_system_.assign(system_id);
    doc_.doctype_force_quirks_ = force_quirks;
  }
```

`src/web/html/tree_builder.hpp`, les membres de la récupération :

```cpp
  // ⚠️ LA PILE PORTE LE NOM, PAS SEULEMENT LA POIGNÉE. Le §7.4 écrit
  // `std::vector<dom::NodeId> open_` ; c'est inimplémentable, et pour une
  // raison qui est DANS le même §7.4 : ce constructeur d'arbre reçoit une
  // `Mutation`, PAS un `Document`, donc il n'a AUCUN lecteur du DOM et ne peut
  // pas relire local_name() d'un élément qu'il vient d'insérer. Les règles 3
  // et 4 sont toutes deux des recherches PAR NOM dans cette pile. Membre
  // privé : la correction est locale à ce fichier.
  struct OpenElement { dom::NodeId id; std::string name; };

  [[nodiscard]] dom::NodeId current() const;
  dom::NodeId ensure_html(dom::SourceSpan sp);
  // ⚠️ LES DEUX PUBLIQUES DE CETTE TÂCHE, listées ici avec les privées pour que
  // le bloc se lise d'un coup -- elles vont dans la section `public:`.
  //   void revalidate_open_elements();
  //   [[nodiscard]] size_t open_elements_for_tests() const;
  dom::NodeId ensure_head(dom::SourceSpan sp);
  dom::NodeId ensure_body(dom::SourceSpan sp);
  void close_open(std::string_view name);       // règle 3
  void close_open_heading();                    // règle 3, h1..h6
  void append_char(const CharacterToken& c);
  void note_encoding(const StartTagToken& t);
  Action switch_to(ContentMode m, std::string_view end_tag);

  Action on(const DoctypeToken& t);
  Action on(const StartTagToken& t);
  Action on(const EndTagToken& t);
  Action on(const CommentToken& t);
  Action on(const CharacterToken& t);
  Action on(const EofToken& t);

  dom::Mutation& mut_;
  dom::NodeId root_;
  std::vector<OpenElement> open_;
  PendingScript pending_;

  dom::NodeId html_, head_, body_;
  bool body_open_ = false;
  // LE DERNIER NŒUD Text OUVERT, pour que mille CharacterToken fassent UN nœud
  // (Mutation::append_data, §8.3). Il est REMIS À kNullNode par CHAQUE autre
  // gestionnaire de jeton : c'est l'invariant qui garantit qu'on ne colle
  // jamais du texte au mauvais parent après une balise.
  dom::NodeId text_run_;
  ContentMode requested_ = ContentMode::Data;
  std::string requested_end_tag_;
  std::optional<text::Encoding> discovered_;
```

`src/web/html/tree_builder.cpp` :

```cpp
namespace {

// LES QUATORZE ÉLÉMENTS VIDES du §7.4, règle 2.
[[nodiscard]] bool is_void(std::string_view n) {
  return n == "area" || n == "base" || n == "br" || n == "col" || n == "embed" ||
         n == "hr" || n == "img" || n == "input" || n == "link" || n == "meta" ||
         n == "param" || n == "source" || n == "track" || n == "wbr";
}

// CE QUI VA DANS <head> tant que <body> n'est pas ouvert. `template` n'y est
// PAS : il est hors périmètre DÉFINITIF (§14.1), pas reporté.
[[nodiscard]] bool is_head_element(std::string_view n) {
  return n == "base" || n == "basefont" || n == "bgsound" || n == "link" ||
         n == "meta" || n == "noscript" || n == "script" || n == "style" ||
         n == "title";
}

[[nodiscard]] bool is_heading(std::string_view n) {
  return n.size() == 2 && n[0] == 'h' && n[1] >= '1' && n[1] <= '6';
}

// LA BORNE DE PORTÉE, ET C'EST ELLE QUI SAUVE LES LISTES IMBRIQUÉES.
// Sans elle, close_open("li") balaie toute la pile et le <li> d'une liste
// INTÉRIEURE ferme le <li> de l'EXTÉRIEURE : la liste extérieure se referme au
// premier élément de l'intérieure et TOUTE LA SUITE DU DOCUMENT remonte d'un
// niveau. C'est la version minimale de « have an element in list item scope »
// de la norme.
// Cas : web_html_tree_the_three_auto_closures, quatrième assertion.
[[nodiscard]] bool is_scope_boundary(std::string_view n) {
  return n == "html" || n == "body" || n == "ul" || n == "ol" || n == "dl" ||
         n == "li" || n == "blockquote" || n == "div" || n == "table" ||
         n == "td" || n == "th";
}

[[nodiscard]] bool is_html_space(char32_t c) {
  return c == 0x09 || c == 0x0A || c == 0x0C || c == 0x0D || c == 0x20;
}

// ⚠️ IL N'Y A NI `charset_param()` NI `ascii_iequals()` DANS CE FICHIER, ET
// C'EST DÉLIBÉRÉ. Une première rédaction les y écrivait, en double de ceux de
// `web/text/sniff.cpp` (tâche 3) -- exactement la duplication que le
// commentaire d'`encoding_of_meta()` dit exister pour empêcher : « sans cet
// accesseur, la règle "charset, sinon http-equiv+content" serait écrite deux
// fois, dans deux modules, et divergerait au premier correctif ». La règle
// vit dans `web/text`, une seule fois, et `note_encoding()` l'appelle.
// L'arête `web/html -> web/text` est AUTORISÉE (§4.2) et déjà empruntée.

}  // namespace

dom::NodeId TreeBuilder::current() const {
  return open_.empty() ? root_ : open_.back().id;
}

// RÈGLE 1 -- LES TROIS SYNTHÈSES, faites par le PREMIER jeton qui les exige et
// jamais d'avance : c'est ce qui laisse un <html lang="fr"> réel porter ses
// attributs au lieu d'atterrir sur un <html> déjà synthétisé.
dom::NodeId TreeBuilder::ensure_html(dom::SourceSpan sp) {
  if (html_.valid()) return html_;
  html_ = mut_.create_element("html", sp);
  (void)mut_.insert_before(root_, html_, dom::kNullNode);
  open_.push_back({html_, "html"});
  return html_;
}

dom::NodeId TreeBuilder::ensure_head(dom::SourceSpan sp) {
  ensure_html(sp);
  if (head_.valid()) {
    if (!body_open_ && (open_.empty() || open_.back().id != head_)) open_.push_back({head_, "head"});
    return head_;
  }
  head_ = mut_.create_element("head", sp);
  (void)mut_.insert_before(html_, head_, dom::kNullNode);
  open_.push_back({head_, "head"});
  return head_;
}

dom::NodeId TreeBuilder::ensure_body(dom::SourceSpan sp) {
  ensure_html(sp);
  // LE <head> EXISTE TOUJOURS, MÊME VIDE : Document::head() ne doit jamais
  // rendre une poignée nulle (§8.2), et title() balaie ses enfants.
  if (!head_.valid()) {
    head_ = mut_.create_element("head", sp);
    (void)mut_.insert_before(html_, head_, dom::kNullNode);
  }
  // On dépile tout ce qui est au-dessus de <html> : le <head> et ce qu'il
  // contenait sont clos par l'ouverture du corps.
  while (open_.size() > 1) open_.pop_back();
  if (body_.valid()) { open_.push_back({body_, "body"}); body_open_ = true; return body_; }
  body_ = mut_.create_element("body", sp);
  (void)mut_.insert_before(html_, body_, dom::kNullNode);
  open_.push_back({body_, "body"});
  body_open_ = true;
  return body_;
}

// RÈGLE 3 -- ET EXACTEMENT LES TROIS AUTO-FERMETURES DU §7.4.
// ⚠️ RIEN D'AUTRE NE FERME UN <p>. La norme fait fermer <p> par tout élément de
// bloc (<div>, <ul>, <h1>…) ; le §7.4 ne liste QUE ces trois règles, et l'écart
// est DÉCLARÉ : « <p>a<div>b</div> » imbrique le <div> DANS le <p>. Le mode
// lecture le rend quand même -- le <div> reste un bloc à part entière (§10.3)
// -- et l'algorithme d'adoption du J5a le corrige.
void TreeBuilder::close_open(std::string_view name) {
  for (size_t i = open_.size(); i > 0; --i) {
    const OpenElement& e = open_[i - 1];
    if (e.name == name) { open_.resize(i - 1); return; }
    if (is_scope_boundary(e.name)) return;
  }
}

// LA REVALIDATION DE LA PILE D'ÉLÉMENTS OUVERTS. Elle dépile les poignées
// MORTES jusqu'au premier nœud vivant, et s'arrête là.
//
// ⚠️ SA BRANCHE DISCRIMINANTE N'A AUCUN PRODUCTEUR DE PRODUCTION AU J2 : seul
// un script peut retirer un élément que la pile tient encore. Dit ici plutôt
// que passé sous silence -- la méthode EST appelée (HtmlParser::
// resume_after_script(), tâche 9), sa branche intéressante ne l'est pas, et
// seul le cas web_html_tree_revalidate_pops_the_dead_handles_only la couvre.
// Sans elle au J3, un script qui fait document.write ET
// parentNode.removeChild(this) insère la suite du document sous un nœud
// DÉTACHÉ, silencieusement. §7.4, §8.4, §15.1 n° 8.
//
// ⚠️ ELLE LIT `Mutation::alive()`, ET C'EST LA SEULE RAISON POUR LAQUELLE CE
// LECTEUR EXISTE : le constructeur d'arbre ne tient pas de `Document`.
//
// ⚠️ DÉPILER, JAMAIS TROUER. Un nœud mort AU MILIEU de la pile ne peut pas
// arriver -- retirer un élément détache tout son sous-arbre, donc tout ce qui
// est au-dessus de lui dans la pile est mort aussi. Balayer depuis le SOMMET
// et s'arrêter au premier vivant est donc exact ET borné.
void TreeBuilder::revalidate_open_elements() {
  while (!open_.empty() && !mut_.alive(open_.back().id)) open_.pop_back();
}

// ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR, et parce que le
// second passage de balayage.py signale une API `_for_tests` que plus aucun
// test n'appelle. Sans lui, `revalidate_open_elements()` n'a AUCUNE propriété
// observable et son cas ne pourrait rien asserter.
size_t TreeBuilder::open_elements_for_tests() const { return open_.size(); }

void TreeBuilder::close_open_heading() {
  for (size_t i = open_.size(); i > 0; --i) {
    const OpenElement& e = open_[i - 1];
    if (is_heading(e.name)) { open_.resize(i - 1); return; }
    if (is_scope_boundary(e.name)) return;
  }
}

TreeBuilder::Action TreeBuilder::switch_to(ContentMode m, std::string_view end_tag) {
  requested_ = m;
  requested_end_tag_ = end_tag;
  return Action::SwitchTokenizer;
}

void TreeBuilder::append_char(const CharacterToken& c) {
  const dom::SourceSpan sp{c.offset, c.end};
  const std::string bytes = encode_utf8(c.ch);
  // LE CAS CHAUD : mille CharacterToken font UN nœud Text, et span.end est
  // ÉTENDU -- c'est ce qui garde text_in_range() exact (§8.3).
  if (text_run_.valid()) { (void)mut_.append_data(text_run_, bytes, sp); return; }
  text_run_ = mut_.create_text(bytes, sp);
  (void)mut_.insert_before(current(), text_run_, dom::kNullNode);
}

void TreeBuilder::note_encoding(const StartTagToken& t) {
  if (discovered_) return;                        // LE PREMIER GAGNE
  // ⚠️ AU-DELÀ DU PRÉ-BALAYAGE SEULEMENT, ET C'EST LA MOITIÉ DU CONTRAT (§6).
  // Dans les kSniffBytes premiers octets, `text::decide()` a DÉJÀ lu ce <meta>
  // et le décodeur est déjà le bon ; le signaler ferait redémarrer le moteur
  // pour arriver au MÊME encodage -- une reconstruction complète de l'arbre,
  // pour rien, sur chaque page ordinaire, qui porte justement son <meta> en
  // tête. Le garde vient de la tâche 3 et il ne bouge pas.
  if (t.offset < text::kSniffBytes) return;
  // ⚠️ UNE SEULE ÉCRITURE DE LA RÈGLE « charset, sinon http-equiv+content »,
  // ET ELLE VIT DANS web/text. C'est pour CE second appelant que
  // `text::encoding_of_meta()` prend un accesseur en std::function : le
  // constructeur d'arbre tient des `html::Attribute`, et l'arête
  // `web/text -> web/html` est INTERDITE (§4.3). Réécrire la règle ici en
  // ferait la seconde copie, et les deux divergeraient au premier correctif.
  //
  // ⚠️ UNE ÉTIQUETTE INCONNUE NE CONSOMME PAS LE TOUR : `encoding_of_meta()`
  // rend nullopt, on ne pose rien, et le <meta> suivant garde sa chance. Sinon
  // un <meta charset="unicode"> en tête d'une page latin-1 masque le vrai
  // <meta> qui suit, et la page sort en mojibake sur CHAQUE accent.
  if (const std::optional<text::Encoding> e = text::encoding_of_meta(
          [&t](std::string_view nom) -> std::string_view {
            for (const Attribute& a : t.attrs) {
              if (a.name == nom) return a.value;
            }
            return {};
          })) {
    discovered_ = *e;
  }
}

std::optional<text::Encoding> TreeBuilder::discovered_encoding() const { return discovered_; }

TreeBuilder::Action TreeBuilder::accept(const Token& t) {
  // std::visit EXHAUSTIF : ajouter un type de jeton sans le traiter ici ne
  // compile pas. C'est le même garde que -Wswitch sur `Yield`, transposé.
  return std::visit([this](const auto& tok) { return this->on(tok); }, t);
}

TreeBuilder::Action TreeBuilder::on(const DoctypeToken& t) {
  text_run_ = dom::kNullNode;
  // Un DOCTYPE après le début du document est IGNORÉ, comme la norme.
  if (html_.valid()) return Action::Continue;
  // LE CINQUIÈME ARGUMENT EST LE SEUL SITE D'APPEL DE `force_quirks` DANS TOUT
  // LE DÉPÔT : c'est lui qui fait de Document::force_quirks() un accesseur et
  // non de la mémoire en écriture seule (§15.1 n° 11).
  const dom::NodeId d = mut_.create_doctype(t.has_name ? t.name : "",
                                            t.has_public_id ? t.public_id : "",
                                            t.has_system_id ? t.system_id : "",
                                            t.force_quirks,
                                            {t.offset, t.end});
  (void)mut_.insert_before(root_, d, dom::kNullNode);
  return Action::Continue;
}

TreeBuilder::Action TreeBuilder::on(const CommentToken& t) {
  text_run_ = dom::kNullNode;
  const dom::NodeId c = mut_.create_comment(t.data, {t.offset, t.end});
  (void)mut_.insert_before(current(), c, dom::kNullNode);
  return Action::Continue;
}

TreeBuilder::Action TreeBuilder::on(const CharacterToken& t) {
  // « AU NIVEAU DE LA TÊTE » : rien d'ouvert au-delà de <html>/<head>. Un
  // <style> ou un <title> ouvert nous en sort, et ses caractères vont DANS lui.
  const bool at_head_level =
      open_.empty() || open_.back().id == html_ || open_.back().id == head_;
  if (!body_open_ && at_head_level) {
    // LES BLANCS N'OUVRENT PAS <body>, et ils sont jetés : le mode lecture les
    // réduirait de toute façon (§10.3), et les garder ferait apparaître un
    // nœud Text vide en tête de chaque document indenté.
    if (is_html_space(t.ch)) return Action::Continue;
    ensure_body({t.offset, t.end});
  }
  append_char(t);
  return Action::Continue;
}

TreeBuilder::Action TreeBuilder::on(const StartTagToken& t) {
  text_run_ = dom::kNullNode;
  const dom::SourceSpan sp{t.offset, t.end};
  const std::string& n = t.name;

  // LES TROIS STRUCTURELS. Le PREMIER porte ses attributs ; les suivants sont
  // IGNORÉS -- pas fusionnés : le constructeur d'arbre n'a aucun lecteur
  // d'attributs (il n'a pas de Document), donc il ne peut pas savoir lesquels
  // sont déjà là, et set_attr() ÉCRASE (§8.3).
  if (n == "html") {
    const bool neuf = !html_.valid();
    ensure_html(sp);
    if (neuf) for (const Attribute& a : t.attrs) (void)mut_.set_attr(html_, a.name, a.value);
    return Action::Continue;
  }
  if (n == "head") {
    if (!body_open_ && !head_.valid()) {
      ensure_head(sp);
      for (const Attribute& a : t.attrs) (void)mut_.set_attr(head_, a.name, a.value);
    }
    return Action::Continue;
  }
  if (n == "body") {
    const bool neuf = !body_.valid();
    ensure_body(sp);
    if (neuf) for (const Attribute& a : t.attrs) (void)mut_.set_attr(body_, a.name, a.value);
    return Action::Continue;
  }

  if (n == "meta") note_encoding(t);

  // RÈGLE 1, seconde moitié : tant que <body> n'est pas ouvert, un élément de
  // <head> y va ; TOUT AUTRE ouvre <body>.
  if (!body_open_) {
    if (is_head_element(n)) ensure_head(sp);
    else ensure_body(sp);
  }

  // RÈGLE 3.
  if (n == "li") close_open("li");
  else if (n == "p") close_open("p");
  else if (is_heading(n)) close_open_heading();

  const dom::NodeId e = mut_.create_element(n, sp);
  (void)mut_.insert_before(current(), e, dom::kNullNode);
  for (const Attribute& a : t.attrs) (void)mut_.set_attr(e, a.name, a.value);

  // RÈGLE 2 : les quatorze vides n'ouvrent JAMAIS, et `self_closing` est ignoré
  // -- sur un vide parce qu'il est redondant, sur un non-vide parce que la
  // norme le traite comme une balise ouvrante ordinaire (<div/> OUVRE).
  if (is_void(n)) return Action::Continue;

  open_.push_back({e, n});

  // LES CINQ MODES DE CONTENU, posés ICI et jamais devinés par le tokeniseur.
  // ⚠️ LE RETOUR À `Data` N'EST PAS FAIT ICI : c'est le tokeniseur qui le fait
  // en reconnaissant la balise fermante appropriée (état *RCDATA end tag name*
  // de la norme, tâche 5). Un switch_to(Data) ajouté ici serait une SECONDE
  // autorité sur le même état, et les deux divergeraient sur <title>a<title>b.
  if (n == "title" || n == "textarea") return switch_to(ContentMode::Rcdata, n);
  if (n == "style" || n == "xmp") return switch_to(ContentMode::Rawtext, n);
  if (n == "script") return switch_to(ContentMode::ScriptData, n);
  if (n == "plaintext") return switch_to(ContentMode::Plaintext, n);
  return Action::Continue;
}

TreeBuilder::Action TreeBuilder::on(const EndTagToken& t) {
  text_run_ = dom::kNullNode;
  const std::string& n = t.name;

  if (n == "html") {
    // LA FIN DÉCLARÉE DU DOCUMENT. Ce qui suit </html> est PERDU, et c'est
    // l'écart assumé du J2 : la norme le reprend dans le mode « after body ».
    open_.clear();
    return Action::Stop;
  }
  if (n == "body") {
    // On dépile JUSQU'À <body> EXCLU : le laisser dans la pile fait que le
    // contenu égaré après </body> atterrit dans le corps, jamais sous <html>.
    while (open_.size() > 1 && open_.back().id != body_) open_.pop_back();
    return Action::Continue;
  }

  size_t found = open_.size();
  for (size_t i = open_.size(); i > 0; --i) {
    if (open_[i - 1].name == n) { found = i - 1; break; }
  }
  if (found == open_.size()) {
    // RÈGLE 4, première moitié : JETÉE SANS BRUIT... à une exception près.
    // RÈGLE 3, dernière clause : </p> sans <p> ouvert CRÉE un <p> vide.
    if (n == "p") {
      if (!body_open_) ensure_body({t.offset, t.end});
      const dom::NodeId p = mut_.create_element("p", {t.offset, t.end});
      (void)mut_.insert_before(current(), p, dom::kNullNode);
    }
    return Action::Continue;
  }
  // RÈGLE 4, seconde moitié : on dépile jusqu'à lui INCLUS -- c'est ce qui fait
  // que <div><span>x</div> ferme AUSSI le <span>.
  open_.resize(found);
  return Action::Continue;
}

TreeBuilder::Action TreeBuilder::on(const EofToken& t) {
  text_run_ = dom::kNullNode;
  // RÈGLE 6 : tout est dépilé, AUCUN nœud n'est jeté. Et la règle 1 tient
  // jusqu'au bout : un document vide a quand même <html>, <head> et <body>,
  // sinon Document::body() serait nul et le mode lecture n'aurait pas de point
  // de départ.
  if (!body_open_) ensure_body({t.offset, t.end});
  open_.clear();
  return Action::Stop;
}
```

---

- [ ] **Étape 4 : le relancer et constater le succès**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_`

Puis les trois vérifications de discrimination, **réellement faites** (§16.3) :

```bash
# 1. La borne de portee : retirer `if (is_scope_boundary(e.name)) return;` de
#    close_open(). Attendu : ECHEC de la 4e assertion de
#    web_html_tree_the_three_auto_closures (la liste imbriquee remonte d'un
#    niveau). Relancer 10 fois -- une garde discriminante une fois sur deux
#    n'est pas discriminante.
for i in $(seq 10); do ./build-release/termos_tests web_html_tree_the_three; done

# 2. La liste d'exclusion : commenter les trois entrees de kExcluded.
#    Attendu : TROIS echecs de web_html5lib_tree_construction_vectors, aux
#    lignes des trois cas, chacun nommant son mecanisme manquant.

# 3. Le compte minimal : lancer avec un repertoire de vecteurs vide.
TERMOS_VECTORS_DIR=/var/tmp/vecteurs-vides ./build-release/termos_tests web_html5lib
#    Attendu : REQUIRE(cases.size() >= vf.min_cases), jamais un vert.
```

⚠️ **La garde `if (discovered_) return;` de `note_encoding()` est discriminée** par la
troisième assertion de `web_html_tree_discovers_a_meta_charset` ; **la garde « étiquette
inconnue ne consomme pas le tour » l'est par la quatrième** ; **le garde
`t.offset < text::kSniffBytes` l'est par sa dernière assertion et par
`web_html_tree_builder_reports_only_a_late_meta_charset` (tâche 3)**. Les trois se vérifient en
les retirant.

⚠️ **Et les deux additions de cette tâche, discriminées elles aussi :**

```bash
# 4. `while (… && !mut_.alive(open_.back().id)) open_.pop_back();` : remplacer
#    la condition par `false` (la méthode ne dépile plus rien).
#    -> web_html_tree_revalidate_pops_the_dead_handles_only, 3e assertion.
#    Puis remplacer `!mut_.alive(...)` par `true` (elle vide TOUT).
#    -> le MEME cas, 2e assertion. Les deux moitiés mordent, et c'est ce qui
#       distingue « elle dépile » de « elle vide ».
# 5. `doc_.doctype_force_quirks_ = force_quirks;` dans create_doctype()
#    -> web_html_tree_carries_the_force_quirks_flag_to_the_document, 2e bloc.
for i in $(seq 10); do ./build-release/termos_tests web_html_tree_revalidate; done
for i in $(seq 10); do ./build-release/termos_tests web_html_tree_carries; done
```

⚠️ **La branche `RunScript` d'`Action` n'a toujours aucun producteur à la fin de cette tâche**
— c'est la tâche 9 qui le lui donne — **et `revalidate_open_elements()` n'a toujours aucun
APPELANT DE PRODUCTION** : elle est livrée ici, avant lui, exactement comme le §15.1 l'exige,
et les deux faits se **déclarent dans le rapport de tâche**, jamais couverts par un test
complaisant.

---

- [ ] **Étape 5 : commiter**

```bash
git add src/web/html/tree_builder.hpp src/web/html/tree_builder.cpp \
        src/web/dom/document.hpp src/web/dom/document.cpp \
        tests/test_web_html.cpp tests/test_web_html5lib.cpp \
        tests/vectors/html5lib/j2-recuperation.dat \
        tests/vectors/html5lib/PROVENANCE.txt && \
git commit -m "feat(html): les six regles de recuperation, et un document mal forme qui produit un arbre

La pile d'elements ouverts porte le NOM et pas seulement la poignee : le
constructeur d'arbre recoit une Mutation et pas un Document, il n'a donc
aucun lecteur du DOM et les regles 3 et 4 cherchent par nom.

La borne de portee de close_open() sauve les listes imbriquees ; sans elle
le <li> d'une liste interieure ferme celui de l'exterieure.

html5lib est branche avec sa liste d'exclusion NOMMEE : trois cas, trois
mecanismes du J5a, et un cas qui echoue si une exclusion ne correspond plus
a rien."
```

---

## Tâche 7 : la marque monotone, et l'invalidation de `rebuild()`

**Contexte.** Jusqu'ici `ReadingModeBuilder::rebuild()` rebâtit **tout**, à chaque appel. Ça
marche, et ça ferait tenir le jalon — jusqu'au premier document de mille paragraphes, où chaque
`Viewport` refait une mise en page complète. Cette tâche pose la couture d'invalidation :
**une marque monotone dans le DOM, jamais nettoyable, et une ligne de flottaison par
consommateur.** C'est la couture où les trois conceptions ont échoué, chacune à sa façon (§9).

**Ce qu'on voit à la fin, et c'est MESURÉ :** un **défilement** ne rebâtit **rien** ; une
**largeur changée** rebâtit **TOUT**. Les deux comptes sortent de
`blocks_rebuilt_for_tests()`, frère exact de `PlainTextPage::layout_count_for_tests()`
(`page.hpp:135`).

⚠️ **UNE CORRECTION DE LA SPEC, ET ELLE PORTE UNE BRANCHE MORTE.** Le §9 donne ce corps :

```cpp
void Mutation::touch(NodeId n) {
  const uint64_t rev = ++doc_.revision_;      // <-- ICI
  for (NodeId a = n; a.valid(); a = doc_.at(a).parent) {
    if (s.subtree >= rev) break;              // <-- L'ARRÊT ANTICIPÉ
```

Avec l'incrément **dans** `touch()`, `rev` est un maximum **frais** : aucun `subtree` existant
ne peut lui être supérieur ou égal, et `break` **ne s'exécute jamais**. C'est du code mort dans
le corps chaud du DOM. Le §9 dit pourtant, en toutes lettres, la chose qui la rend vivante :
« `revision_` s'incrémente **par mutation** [...] l'arrêt anticipé ne se déclenche qu'à
l'intérieur d'une mutation qui touche **deux parents** (un déplacement) ». **C'est la prose qui
a raison contre le bloc de code.** L'incrément sort de `touch()` et remonte dans chaque méthode
publique de `Mutation` ; `touch()` prend la révision **en paramètre**. `touch()` est un membre
**privé** : la correction est locale à `mutation.cpp`, aucune des 89 signatures publiques ne
bouge, et l'arrêt anticipé gagne un producteur — le déplacement d'un nœud entre deux parents
qui partagent un ancêtre.

**Fichiers :**
- Modifier : `src/web/dom/document.hpp` (`Slot::subtree`, `revision_`, `propagation_steps_`,
  les trois accesseurs)
- Modifier : `src/web/dom/document.cpp` (les trois accesseurs)
- Modifier : `src/web/dom/mutation.hpp` (`void touch(NodeId n, uint64_t rev);`)
- Modifier : `src/web/dom/mutation.cpp` (l'appel de `touch()` dans **les huit** verbes)
- Modifier : `src/web/paint/reading_mode.cpp` (la péremption à trois entrées)
- Modifier : `src/web/engine/html_page.hpp` (`blocks_rebuilt_for_tests()`)
- Test : `tests/test_web_dom.cpp` *(O4)*, `tests/test_web_paint.cpp` *(les trois entrées de
  péremption, la reprise, le différentiel)*

**Interfaces :**

- Consomme (tâche 2) :
  - `dom::Document::root()`, `[[nodiscard]] bool alive(NodeId) const`,
    `kind()`, `parent()`, `first_child()`, `next_sibling()`, `local_name()`, `data()`,
    `attr()`, `span()`, `head()`, `body()`, `node_count_for_tests()`,
    `static constexpr size_t kMaxNodes`
  - `dom::Document::Slot` *(privé : `kind, gen, parent, first, last, prev, next, name, data,
    attrs, span, alive`)*, `std::deque<Slot> slots_`, `friend class Mutation`
  - `dom::Mutation` — les onze verbes du §8.3, tels quels
  - `paint::Segment{std::string text; sshos::Style style; std::vector<size_t> col_source; dom::NodeId node;}`,
    `paint::RowLine{std::vector<Segment> segments;}`,
    `paint::Block{dom::NodeId owner; std::vector<RowLine> rows;}` — ⚠️ **DEUX champs
    seulement.** `built_at_revision` et `built_at_cols` sont **produits par cette tâche** : la
    tâche 2 les a explicitement laissés de côté (« deux champs ÉCRITS ET JAMAIS LUS »)
  - `paint::DisplayList::height()`, `row(uint32_t)`, `text_in_range(size_t,size_t)`,
    `source_at(uint16_t,uint32_t)`, `node_at(uint16_t,uint32_t)`,
    `[[nodiscard]] uint32_t blocks_rebuilt_for_tests() const`
  - `[[nodiscard]] Halt paint::ReadingModeBuilder::rebuild(const dom::Document&, uint16_t,
    Interrupt&, DisplayList&)`
  - `web::HtmlPage::HtmlPage(std::string source, std::string_view charset_label, Url base)`
    *(**tâche 3** : c'est elle qui insère le paramètre du milieu, pas la tâche 2)*,
    `Halt layout(uint16_t, Interrupt&) override`, `paint(Grid&, uint32_t, uint16_t) const override`
- Consomme (J1) : `sshos::web::Interrupt` (`poll()`, `stopped()`, `request_stop()`, `reset()`,
  `kPollInterval == 256`, `polls_for_tests()`), `sshos::web::Halt{Done, Stopped}` (tâche 1)
- Produit :
  - `[[nodiscard]] uint64_t dom::Document::revision() const`
  - `[[nodiscard]] uint64_t dom::Document::subtree_modified(NodeId n) const`
  - `[[nodiscard]] size_t dom::Document::propagation_steps_for_tests() const`
  - `void dom::Mutation::touch(NodeId n, uint64_t rev)` *(privé)*
  - `[[nodiscard]] uint32_t web::HtmlPage::blocks_rebuilt_for_tests() const`
  - `bool paint::Block::built_at_revision`, `::built_at_cols`, `::built_at_first` — les trois
    estampilles ; les deux premières viennent du §10.1, la troisième de la règle de
    l'interligne (tâche 8), et **les trois se posent ensemble**
  - les quatre verbes que `rebuild()` emploie et que **la tâche 8 consomme** :
    ```cpp
    // src/web/paint/display_list.hpp -- dans DisplayList, section privée,
    // `friend class ReadingModeBuilder` étant déjà le seul écrivain (tâche 2).
    void resize_owners(const std::vector<dom::NodeId>& proprietaires);  // aligne blocs_
    [[nodiscard]] Block& block_at(size_t i);                            // le i-ème bloc
    void note_rebuilt();                                                // ++rebuilt_
    void reindex();                                                     // recalcule les hauteurs
    ```
    ⚠️ **Ils sont PRIVÉS et `ReadingModeBuilder` en est le seul ami**, exactement comme
    `Mutation` l'est de `Document` : une liste d'affichage qu'un second écrivain pourrait
    remodeler perdrait la propriété que `blocks_rebuilt_for_tests()` existe pour rendre
    observable. Le contrat d'interface de cette tâche les taisait ; le corps de l'étape 3 les
    écrit, et c'est le contrat qui mentait.
  - la **règle de péremption d'un bloc**, à trois entrées, que la tâche 8 étend sans la toucher

---

- [ ] **Étape 1 : écrire le test qui échoue**

D'abord **O4**, dans `tests/test_web_dom.cpp`. La seconde implémentation est **scolaire** et
**n'emprunte rien** au `Document` : sa propre table, un parcours **complet**, aucun arrêt
anticipé.

```cpp
namespace {

// O4 -- LA SECONDE IMPLÉMENTATION, DANS LE FICHIER DE TEST.
//
// ⚠️ ELLE N'EMPRUNTE RIEN AU Document : ni son champ `subtree`, ni son
// compteur. C'est ce que la coupe du champ `modified` (décision 7) impose, et
// c'est plus juste ainsi -- une implémentation scolaire qui lit les champs de
// celle qu'elle vérifie s'accorde avec elle PAR CONSTRUCTION.
//
// Elle tient sa propre table « poignée -> date de modification DIRECTE »,
// alimentée par le SCÉNARIO. Ce que ça couple, et il faut le dire : le
// scénario redit QUEL nœud chaque opération touche. L'oracle porte donc sur la
// PROPAGATION, pas sur le choix du nœud touché -- ce choix-là, c'est
// l'assertion 3 (remove) et le différentiel de bout en bout qui le couvrent.
class NaiveMark {
 public:
  void touched(dom::NodeId n) { direct_[key(n)] = ++clock_; }
  [[nodiscard]] uint64_t clock() const { return clock_; }

  [[nodiscard]] uint64_t subtree(const dom::Document& doc, dom::NodeId n) const {
    uint64_t best = value(n);
    for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
      const uint64_t sub = subtree(doc, *c);
      if (sub > best) best = sub;
    }
    return best;
  }

 private:
  static uint64_t key(dom::NodeId n) {
    return (static_cast<uint64_t>(n.gen) << 32) | n.index;
  }
  uint64_t value(dom::NodeId n) const {
    const auto it = direct_.find(key(n));
    return it == direct_.end() ? 0 : it->second;
  }
  std::map<uint64_t, uint64_t> direct_;
  uint64_t clock_ = 0;
};

// Tous les nœuds VIVANTS atteignables depuis la racine, en ordre de document.
std::vector<dom::NodeId> all_nodes(const dom::Document& doc, dom::NodeId n) {
  std::vector<dom::NodeId> out{n};
  for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
    const std::vector<dom::NodeId> sub = all_nodes(doc, *c);
    out.insert(out.end(), sub.begin(), sub.end());
  }
  return out;
}

size_t depth_of(const dom::Document& doc, dom::NodeId n) {
  size_t d = 0;
  for (std::optional<dom::NodeId> a = n; a; a = doc.parent(*a)) ++d;
  return d;
}

}  // namespace

// O4, ASSERTION 1 -- EXACT, JAMAIS CONSERVATEUR.
TEST(web_dom_the_mark_matches_a_naive_full_walk) {
  dom::Document doc;
  dom::Mutation mut(doc);
  NaiveMark naive;

  // Un arbre à trois niveaux : racine > a > {b, c > d}.
  const dom::NodeId a = mut.create_element("a", {0, 1});  naive.touched(a);
  CHECK(mut.insert_before(doc.root(), a, dom::kNullNode)); naive.touched(a);
  const dom::NodeId b = mut.create_element("b", {1, 2});  naive.touched(b);
  CHECK(mut.insert_before(a, b, dom::kNullNode));          naive.touched(a);
  const dom::NodeId c = mut.create_element("c", {2, 3});  naive.touched(c);
  CHECK(mut.insert_before(a, c, dom::kNullNode));          naive.touched(a);
  const dom::NodeId d = mut.create_text("d", {3, 4});     naive.touched(d);
  CHECK(mut.insert_before(c, d, dom::kNullNode));          naive.touched(c);

  CHECK_EQ(doc.revision(), naive.clock());
  for (dom::NodeId n : all_nodes(doc, doc.root())) {
    CHECK_EQ(doc.subtree_modified(n), naive.subtree(doc, n));
  }

  // Une mutation profonde remonte jusqu'à la racine, et pas plus loin.
  CHECK(mut.append_data(d, "e", {4, 5}));                  naive.touched(d);
  for (dom::NodeId n : all_nodes(doc, doc.root())) {
    CHECK_EQ(doc.subtree_modified(n), naive.subtree(doc, n));
  }
}

// O4, ASSERTION 2 -- LA BORNE DE FINESSE.
// ⚠️ SANS ELLE, UNE IMPLÉMENTATION QUI MARQUE TOUT PASSE L'ASSERTION 1 --
// c'est-à-dire un test qui n'assère rien, le défaut le plus cher du projet.
TEST(web_dom_a_mutation_marks_exactly_the_node_and_its_ancestors) {
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId a = mut.create_element("a", {0, 1});
  CHECK(mut.insert_before(doc.root(), a, dom::kNullNode));
  const dom::NodeId frere = mut.create_element("frere", {1, 2});
  CHECK(mut.insert_before(doc.root(), frere, dom::kNullNode));
  const dom::NodeId b = mut.create_element("b", {2, 3});
  CHECK(mut.insert_before(a, b, dom::kNullNode));
  const dom::NodeId c = mut.create_element("c", {3, 4});
  CHECK(mut.insert_before(b, c, dom::kNullNode));

  const size_t avant = doc.propagation_steps_for_tests();
  CHECK(mut.set_attr(c, "id", "x"));
  const uint64_t rev = doc.revision();

  // EXACTEMENT c et ses ancêtres portent la révision courante.
  for (dom::NodeId n : all_nodes(doc, doc.root())) {
    const bool ancetre = (n == c || n == b || n == a || n == doc.root());
    CHECK_EQ(doc.subtree_modified(n) == rev, ancetre);
  }
  // ET LE COMPTE DE PAS EST EXACTEMENT LA PROFONDEUR : root, a, b, c = 4.
  CHECK_EQ(doc.propagation_steps_for_tests() - avant, depth_of(doc, c));
  CHECK_EQ(depth_of(doc, c), size_t(4));
}

// O4, ASSERTION 3 -- remove() MARQUE L'ANCIEN PARENT, PAS L'ENFANT.
// ⚠️ LE CONTRAT A UN PIÈGE CHER : l'enfant retiré n'a plus de chaîne
// d'ancêtres à remonter. Le marquer laisserait la boîte de l'ancien parent
// PROPRE -- c'est-à-dire LE PARAGRAPHE SUPPRIMÉ QUI RESTE À L'ÉCRAN.
TEST(web_dom_removing_a_child_marks_the_old_parent_not_the_child) {
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId p = mut.create_element("p", {0, 1});
  CHECK(mut.insert_before(doc.root(), p, dom::kNullNode));
  const dom::NodeId t = mut.create_text("x", {1, 2});
  CHECK(mut.insert_before(p, t, dom::kNullNode));

  const uint64_t avant_enfant = doc.subtree_modified(t);
  CHECK(mut.remove(t));
  CHECK_EQ(doc.subtree_modified(p), doc.revision());
  CHECK_EQ(doc.subtree_modified(t), avant_enfant);   // INCHANGÉE
}

// L'ARRÊT ANTICIPÉ A UN PRODUCTEUR, ET IL EN A EXACTEMENT UN : le DÉPLACEMENT,
// qui touche DEUX parents SOUS LA MÊME RÉVISION. Sans le `break`, la seconde
// remontée refait tout le chemin commun jusqu'à la racine.
TEST(web_dom_a_move_stops_early_at_the_common_ancestor) {
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId g = mut.create_element("g", {0, 1});
  CHECK(mut.insert_before(doc.root(), g, dom::kNullNode));
  const dom::NodeId x = mut.create_element("x", {1, 2});
  CHECK(mut.insert_before(g, x, dom::kNullNode));
  const dom::NodeId y = mut.create_element("y", {2, 3});
  CHECK(mut.insert_before(g, y, dom::kNullNode));
  const dom::NodeId t = mut.create_text("t", {3, 4});
  CHECK(mut.insert_before(x, t, dom::kNullNode));

  const size_t avant = doc.propagation_steps_for_tests();
  CHECK(mut.insert_before(y, t, dom::kNullNode));   // DÉPLACEMENT x -> y
  const size_t pas = doc.propagation_steps_for_tests() - avant;

  // x, g, root (3) pour l'ancien parent ; y SEUL (1) pour le nouveau, parce
  // que g et root portent DÉJÀ la révision. Quatre, jamais six.
  CHECK_EQ(pas, size_t(4));
}
```

Puis les trois entrées de péremption, la reprise et le différentiel, dans
`tests/test_web_paint.cpp` :

```cpp
namespace {

// Un arbre minimal SANS analyseur : trois paragraphes sous <body>, chacun avec
// son texte. Bâti par la porte, comme tout le reste.
struct TroisParagraphes {
  dom::Document doc;
  dom::NodeId body, p1, p2, p3;
  explicit TroisParagraphes() {
    dom::Mutation mut(doc);
    const dom::NodeId html = mut.create_element("html", {0, 0});
    (void)mut.insert_before(doc.root(), html, dom::kNullNode);
    const dom::NodeId head = mut.create_element("head", {0, 0});
    (void)mut.insert_before(html, head, dom::kNullNode);
    body = mut.create_element("body", {0, 0});
    (void)mut.insert_before(html, body, dom::kNullNode);
    p1 = ajoute(mut, "un deux trois quatre cinq", 0);
    p2 = ajoute(mut, "six sept huit neuf dix", 40);
    p3 = ajoute(mut, "onze douze treize quatorze", 80);
  }
  dom::NodeId ajoute(dom::Mutation& mut, std::string_view texte, size_t at) {
    const dom::NodeId p = mut.create_element("p", {at, at + 3});
    (void)mut.insert_before(body, p, dom::kNullNode);
    const dom::NodeId t = mut.create_text(texte, {at + 3, at + 3 + texte.size()});
    (void)mut.insert_before(p, t, dom::kNullNode);
    return p;
  }
};

// Une Interrupt qui s'arme à la n-ième CONSULTATION de sa source -- pas au
// n-ième poll() : Interrupt::poll() ne consulte qu'un passage sur
// kPollInterval (interrupt.cpp:15).
Interrupt after_n_polls(int n) {
  auto reste = std::make_shared<int>(n);
  return Interrupt([reste] {
    if (*reste > 0) { --*reste; return false; }
    return true;
  });
}

}  // namespace

// LA PREMIÈRE ENTRÉE : subtree_modified(owner) > built_at_revision.
// Une SECONDE mise en page sans mutation et à largeur constante ne rebâtit
// AUCUN bloc. C'est le frère exact de web_page_scrolling_does_not_relayout.
TEST(web_paint_reading_mode_a_second_pass_rebuilds_nothing) {
  TroisParagraphes t;
  paint::ReadingModeBuilder b;
  paint::DisplayList l;
  Interrupt none;

  CHECK(b.rebuild(t.doc, 20, none, l) == Halt::Done);
  const uint32_t apres_un = l.blocks_rebuilt_for_tests();
  CHECK(apres_un >= 3u);

  CHECK(b.rebuild(t.doc, 20, none, l) == Halt::Done);
  CHECK_EQ(l.blocks_rebuilt_for_tests(), apres_un);      // RIEN

  // UNE mutation, UN bloc rebâti -- pas trois.
  {
    dom::Mutation mut(t.doc);
    CHECK(mut.set_attr(t.p2, "id", "cible"));
  }
  CHECK(b.rebuild(t.doc, 20, none, l) == Halt::Done);
  CHECK_EQ(l.blocks_rebuilt_for_tests(), apres_un + 1u);
}

// LA SECONDE ENTRÉE : built_at_cols != cols.
// ⚠️ UN CHANGEMENT DE LARGEUR N'EST PAS UNE MUTATION DU DOM. Piloter la
// reconstruction par un vidage de la liste ferait qu'AUCUNE marque ne serait
// périmée et que rebuild() ne produirait RIEN -- ÉCRAN BLANC AU PREMIER
// REDIMENSIONNEMENT, en production, au J2.
TEST(web_paint_reading_mode_a_width_change_rebuilds_every_block) {
  TroisParagraphes t;
  paint::ReadingModeBuilder b;
  paint::DisplayList l;
  Interrupt none;

  CHECK(b.rebuild(t.doc, 40, none, l) == Halt::Done);
  const uint32_t apres_40 = l.blocks_rebuilt_for_tests();
  const uint32_t h40 = l.height();

  CHECK(b.rebuild(t.doc, 12, none, l) == Halt::Done);
  // TOUT est rebâti : les trois blocs, plus rien de moins.
  CHECK_EQ(l.blocks_rebuilt_for_tests() - apres_40, apres_40);
  // ET LE RÉSULTAT A VRAIMENT CHANGÉ : une reconstruction qui ne replie pas
  // autrement n'est pas une reconstruction.
  CHECK(l.height() > h40);
}

// LA TROISIÈME ENTRÉE : le bloc n'existe pas encore -- et la REPRISE.
// ⚠️ SANS LA REPRISE, un Stop répété ferait RECOMMENCER à chaque tour et le
// document n'avancerait JAMAIS (§5.3 : `une_mise_en_page = true` renvoie au
// sommet de run() dans les deux cas).
TEST(web_paint_reading_mode_an_interrupted_rebuild_resumes_where_it_stopped) {
  TroisParagraphes t;
  paint::ReadingModeBuilder b;
  paint::DisplayList l;

  Interrupt coupe = after_n_polls(0);      // s'arme à la première consultation
  const Halt h1 = b.rebuild(t.doc, 8, coupe, l);
  CHECK(h1 == Halt::Stopped);
  const uint32_t partiel = l.blocks_rebuilt_for_tests();
  CHECK(partiel >= 1u);

  Interrupt none;
  const Halt h2 = b.rebuild(t.doc, 8, none, l);
  CHECK(h2 == Halt::Done);
  // LA REPRISE, PAS LA REPRISE À ZÉRO : les blocs déjà bâtis portaient leur
  // built_at_revision ET leur built_at_cols, donc ils ne sont pas refaits.
  CHECK(l.blocks_rebuilt_for_tests() - partiel < 3u);

  // ET LE RÉSULTAT EST LE MÊME QU'UNE CONSTRUCTION D'UN SEUL TENANT.
  paint::ReadingModeBuilder b2;
  paint::DisplayList l2;
  Interrupt none2;
  CHECK(b2.rebuild(t.doc, 8, none2, l2) == Halt::Done);
  REQUIRE_EQ(l.height(), l2.height());
  for (uint32_t y = 0; y < l.height(); ++y) CHECK_EQ(row_text(l, y), row_text(l2, y));
}

// LE DÉFILEMENT, DANS LE CHEMIN DE PRODUCTION : paint() NE REBÂTIT RIEN.
TEST(web_paint_scrolling_an_html_page_rebuilds_nothing) {
  HtmlPage page("<p>un deux trois</p><p>quatre cinq six</p><p>sept huit</p>",
                "utf-8", *parse_url("file:///p.html"));
  Interrupt none;
  CHECK(page.layout(20, none) == Halt::Done);
  const uint32_t apres = page.blocks_rebuilt_for_tests();

  for (uint32_t s = 0; s < 100; ++s) {
    Grid g;
    page.paint(g, s, 5);
  }
  CHECK_EQ(page.blocks_rebuilt_for_tests(), apres);
}

// LE DISCRIMINANT RÉEL DE LA MARQUE : DIFFÉRENTIEL DE BOUT EN BOUT.
// ⚠️ L'assertion 3 d'O4 ne suffit pas seule (§16.1) : liste d'affichage
// PILOTÉE PAR LA MARQUE contre reconstruction COMPLÈTE, comparées ligne pour
// ligne, sur une séquence de mutations aléatoires à GRAINE FIXE. Un échec se
// rejoue depuis sa seule graine.
TEST(web_paint_incremental_matches_a_full_rebuild_under_random_mutations) {
  struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed) {}
    uint64_t next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return s * 0x2545F4914F6CDD1Dull; }
    uint32_t below(uint32_t n) { return static_cast<uint32_t>(next() % n); }
  };

  TroisParagraphes t;
  paint::ReadingModeBuilder inc;
  paint::DisplayList incrementale;
  Rng rng(0x5EED2026u);

  for (int tour = 0; tour < 200; ++tour) {
    {
      dom::Mutation mut(t.doc);
      const dom::NodeId cible = (rng.below(3) == 0) ? t.p1 : (rng.below(2) ? t.p2 : t.p3);
      switch (rng.below(3)) {
        case 0: {
          const dom::NodeId e = mut.create_element("b", {0, 0});
          CHECK(mut.insert_before(cible, e, dom::kNullNode));
          const dom::NodeId x = mut.create_text("gras", {0, 4});
          CHECK(mut.insert_before(e, x, dom::kNullNode));
          break;
        }
        case 1: {
          if (const std::optional<dom::NodeId> c = t.doc.first_child(cible)) {
            CHECK(mut.append_data(*c, " mot", {0, 4}) || t.doc.kind(*c) != dom::NodeKind::Text);
          }
          break;
        }
        default: {
          if (const std::optional<dom::NodeId> c = t.doc.first_child(cible)) {
            if (t.doc.next_sibling(*c)) (void)mut.remove(*t.doc.next_sibling(*c));
          }
          break;
        }
      }
    }
    const uint16_t cols = static_cast<uint16_t>(8 + rng.below(40));
    Interrupt none;
    CHECK(inc.rebuild(t.doc, cols, none, incrementale) == Halt::Done);

    paint::ReadingModeBuilder plein;
    paint::DisplayList complete;
    Interrupt none2;
    CHECK(plein.rebuild(t.doc, cols, none2, complete) == Halt::Done);

    if (incrementale.height() != complete.height()) {
      th::fail(__FILE__, __LINE__,
               "graine 0x5EED2026, tour " + std::to_string(tour) + " : hauteurs " +
                   std::to_string(incrementale.height()) + " vs " +
                   std::to_string(complete.height()));
      return;
    }
    for (uint32_t y = 0; y < complete.height(); ++y) {
      if (row_text(incrementale, y) != row_text(complete, y)) {
        th::fail(__FILE__, __LINE__,
                 "graine 0x5EED2026, tour " + std::to_string(tour) + ", rangee " +
                     std::to_string(y) + "\n       incrementale = " +
                     th::show(row_text(incrementale, y)) + "\n       complete     = " +
                     th::show(row_text(complete, y)));
        return;
      }
    }
  }
}
```

---

- [ ] **Étape 2 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_dom_ && ./build-release/termos_tests web_paint_`

Attendu : **ÉCHEC DE COMPILATION** — « `no member named 'revision' in
'sshos::web::dom::Document'` », puis « `no member named 'subtree_modified'` »,
« `no member named 'propagation_steps_for_tests'` », « `no member named
'blocks_rebuilt_for_tests' in 'sshos::web::HtmlPage'` ». Une fois les accesseurs déclarés mais
`touch()` absent et `rebuild()` inchangé :

```
  FAIL tests/test_web_dom.cpp:NNN  CHECK_EQ(doc.revision(), naive.clock())
       obtenu = 0
       attendu = 8
  FAIL tests/test_web_paint.cpp:NNN  CHECK_EQ(l.blocks_rebuilt_for_tests(), apres_un)
       obtenu = 6
       attendu = 3
```

Le second est **le** message à obtenir : `rebuild()` refait tout, donc la seconde passe double
le compteur.

---

- [ ] **Étape 3 : l'implémentation minimale**

`src/web/dom/document.hpp` — trois accesseurs **en lecture seule**, deux champs, un champ par
créneau :

```cpp
  // LA MARQUE DE SALETÉ -- §9. Purement en LECTURE : rien ne se nettoie, donc
  // il n'y a PAS de second écrivain à exposer, donc la promesse du §8.2
  // (« aucune méthode publique non-const ») ne PEUT PAS se casser.
  //
  // ⚠️ PAS DE last_modified(n) PAR NŒUD (décision 7) : ni l'accesseur, ni le
  // champ. 8 octets par nœud, soit 8 Mio au plafond kMaxNodes, pour un
  // consommateur -- l'invalidation par nœud -- qui n'arrive qu'au J4. Sur une
  // FEUILLE, subtree_modified() EST déjà la date de sa propre modification.
  [[nodiscard]] uint64_t revision() const { return revision_; }

  // 0 sur une poignée morte -- une ABSENCE, jamais une date plausible.
  [[nodiscard]] uint64_t subtree_modified(NodeId n) const;

  // LE COÛT, MESURÉ ET NON SUPPOSÉ : O(profondeur) par mutation, soit
  // O(n × profondeur) pour une analyse complète. Lu par
  // web_dom_a_mutation_marks_exactly_the_node_and_its_ancestors, qui en fait
  // la BORNE DE FINESSE de l'oracle O4 -- sans elle, une implémentation qui
  // marque TOUT passe la première assertion.
  [[nodiscard]] size_t propagation_steps_for_tests() const { return propagation_steps_; }
```

```cpp
// src/web/dom/document.cpp
uint64_t Document::subtree_modified(NodeId n) const {
  if (!alive(n)) return 0;
  return slots_[n.index].subtree;
}
```

`src/web/dom/mutation.hpp` :

```cpp
 private:
  // LE SEUL ÉCRIVAIN DE LA MARQUE, et il n'y a qu'un point. §9.
  //
  // ⚠️ `rev` EST UN PARAMÈTRE, ET C'EST CE QUI DONNE À L'ARRÊT ANTICIPÉ SON
  // SEUL PRODUCTEUR. Le §9 de la spec écrit `const uint64_t rev =
  // ++doc_.revision_;` DANS ce corps ; avec l'incrément ici, `rev` est un
  // maximum FRAIS, aucun `subtree` existant ne peut lui être >=, et le `break`
  // ne s'exécute JAMAIS -- du code mort dans le corps chaud du DOM. La prose du
  // même §9 dit la chose qui le rend vivant : « revision_ s'incrémente PAR
  // MUTATION [...] l'arrêt anticipé ne se déclenche qu'à l'intérieur d'une
  // mutation qui touche DEUX parents (un déplacement) ». C'est la prose qui a
  // raison contre le bloc de code. L'incrément vit donc dans chaque verbe
  // public, une fois, APRÈS validation.
  // Cas : web_dom_a_move_stops_early_at_the_common_ancestor
  void touch(NodeId n, uint64_t rev);
  Document& doc_;
```

`src/web/dom/mutation.cpp` :

```cpp
void Mutation::touch(NodeId n, uint64_t rev) {
  if (!doc_.alive(n)) return;
  for (NodeId a = n; a.valid(); a = doc_.slots_[a.index].parent) {
    Document::Slot& s = doc_.slots_[a.index];
    if (s.subtree >= rev) break;          // L'ARRÊT ANTICIPÉ
    s.subtree = rev;
    ++doc_.propagation_steps_;
  }
}
```

Puis **les dix verbes** — `create_element`, `create_text`, `create_comment`, `create_doctype`,
`insert_before`, `remove`, `set_attr`, `append_data`, `set_data`, `destroy` ; `clear_children`
n'en est pas un, il délègue à `remove()` — chacun avec son incrément **après validation** : une
opération refusée ne doit pas déplacer la ligne de flottaison des consommateurs.

```cpp
// LES QUATRE CRÉATIONS -- le nœud est DÉTACHÉ, la remontée s'arrête sur lui.
NodeId Mutation::create_element(std::string_view local_name, SourceSpan span) {
  /* … corps de la tâche 2, inchangé … */
  if (!n.valid()) return kNullNode;                 // kMaxNodes atteint
  touch(n, ++doc_.revision_);
  return n;
}
// idem create_text, create_comment, create_doctype.

bool Mutation::insert_before(NodeId parent, NodeId child, NodeId before) {
  /* … les cinq refus de la tâche 2 : poignée morte, cycle, `before` pas enfant,
       `parent` ni Document ni Element … */
  // ⚠️ RELEVÉ AVANT `detach()`, ET C'EST LA MOITIÉ QUI COMPTE : après le
  // détachement, `child.parent` vaut kNullNode et l'ancien parent est perdu.
  // Une rédaction qui laissait cette ligne en commentaire rendait `ancien`
  // utilisé et jamais déclaré dans DEUX verbes.
  const NodeId ancien = doc_.slots_[child.index].parent;
  /* … détachement puis chaînage, corps de la tâche 2 … */
  // ⚠️ UNE SEULE RÉVISION POUR LES DEUX PARENTS : c'est CE partage qui fait
  // que la seconde remontée s'arrête à l'ancêtre commun.
  const uint64_t rev = ++doc_.revision_;
  if (ancien.valid()) touch(ancien, rev);
  touch(parent, rev);
  return true;
}

bool Mutation::remove(NodeId child) {
  /* … refus de la tâche 2 … */
  const NodeId ancien = doc_.slots_[child.index].parent;   // AVANT le dénouage
  /* … dénouage … */
  // ⚠️ SUR L'ANCIEN PARENT, JAMAIS SUR L'ENFANT. L'enfant retiré n'a plus de
  // chaîne d'ancêtres à remonter ; le marquer laisserait la boîte de l'ancien
  // parent PROPRE -- c'est-à-dire LE PARAGRAPHE SUPPRIMÉ QUI RESTE À L'ÉCRAN.
  if (ancien.valid()) touch(ancien, ++doc_.revision_);
  return true;
}

bool Mutation::set_attr(NodeId elem, std::string_view name, std::string_view value) {
  /* … corps de la tâche 2 … */
  touch(elem, ++doc_.revision_);
  return true;
}
// idem append_data(text_node, …) et set_data(node, …) : touch sur le nœud.

bool Mutation::destroy(NodeId node) {
  if (!doc_.alive(node)) return false;
  if (node == doc_.root_) return false;
  // MÊME RELEVÉ, MÊME RAISON QUE DANS insert_before() : avant `detach()`.
  const NodeId ancien = doc_.slots_[node.index].parent;
  // ⚠️ ET LA MARQUE EST POSÉE AVANT LA LIBÉRATION DU CRÉNEAU : après, la
  // poignée est morte, `touch()` sort sur son premier `if (!doc_.alive(n))` et
  // la boîte de l'ancien parent resterait PROPRE -- le nœud détruit qui reste
  // à l'écran, exactement le piège de `remove()`.
  if (ancien.valid()) touch(ancien, ++doc_.revision_);
  /* … corps de la tâche 2 : dénouage, libération du créneau, ++gen en sautant 0 … */
  return true;
}

// clear_children() N'A RIEN À AJOUTER : il est écrit en termes de remove(),
// donc chaque retrait marque déjà le parent. C'est aussi ce qui lui donne son
// appelant de production au J2 (le redémarrage d'encodage, §6).
```

`src/web/paint/reading_mode.cpp` — la péremption **à trois entrées** :

```cpp
Halt ReadingModeBuilder::rebuild(const dom::Document& doc, uint16_t cols,
                                 Interrupt& in, DisplayList& out) {
  // ⚠️ IL N'Y A PAS DE out.clear(). Un changement de LARGEUR n'est PAS une
  // mutation du DOM : le piloter par un vidage ferait qu'AUCUNE marque ne
  // serait périmée et que rebuild() ne produirait RIEN -- ÉCRAN BLANC AU
  // PREMIER REDIMENSIONNEMENT, en production, au J2.
  // Cas : web_paint_reading_mode_a_width_change_rebuilds_every_block
  //
  // La liste des PROPRIÉTAIRES vient de l'arbre, pas de la liste : c'est elle
  // qui décide combien de blocs existent, et dans quel ordre.
  const std::vector<dom::NodeId> proprietaires = block_owners(doc);
  out.resize_owners(proprietaires);   // aligne blocs_ sur les propriétaires

  for (size_t i = 0; i < proprietaires.size(); ++i) {
    Block& b = out.block_at(i);
    const bool premier = (i == 0);
    const bool perime = b.owner != proprietaires[i] ||
                        doc.subtree_modified(proprietaires[i]) > b.built_at_revision ||
                        b.built_at_cols != cols ||
                        b.built_at_first != premier;
    if (!perime) continue;

    // GRAIN DE L'INTERRUPTION : LA RANGÉE, plus un poll tous les kScanChunk
    // glyphes À L'INTÉRIEUR d'une rangée -- exactement les deux grains de
    // wrap_line() (page.cpp), et pour la même raison : ni le bloc seul (un
    // <pre> de 8 Mio est UN bloc) ni le glyphe seul (une page de mille <p>
    // courts) ne borne l'autre forme.
    in.poll();
    if (in.stopped()) { out.reindex(); return Halt::Stopped; }

    b.owner = proprietaires[i];
    b.rows.clear();
    if (build_block(doc, b.owner, cols, premier, in, b) == Halt::Stopped) {
      // ⚠️ LE BLOC PARTIEL N'EST PAS ESTAMPILLÉ : il reste périmé, et la
      // reprise le refera. Estampiller ici graverait une rangée manquante
      // pour toujours.
      out.reindex();
      return Halt::Stopped;
    }
    // ⚠️ LES TROIS ESTAMPILLES, ENSEMBLE. En oublier une fait boucler la
    // reconstruction à chaque tour : la ligne de flottaison n'avance jamais.
    b.built_at_revision = doc.revision();
    b.built_at_cols = cols;
    b.built_at_first = premier;
    out.note_rebuilt();
  }
  out.reindex();
  return Halt::Done;
}
```

Et l'addition à `src/web/paint/display_list.hpp` :

```cpp
  // ⚠️ LA TROISIÈME ENTRÉE DE PÉREMPTION, ET ELLE EST POSITIONNELLE. Le bloc
  // de TÊTE ne porte pas d'interligne (tâche 8, « la règle de l'interligne ») :
  // sa position dans la liste entre donc dans ce qui a été bâti, exactement
  // comme `cols`. Sans ce champ, un bloc qui passe de la tête au second rang
  // -- ce qu'un document.write du J3 produira -- garde un interligne manquant
  // que rien ne rend périmé.
  bool built_at_first = false;
```

`src/web/engine/html_page.hpp` :

```cpp
  // FRÈRE EXACT de PlainTextPage::layout_count_for_tests() (page.hpp:135) : il
  // rend observable la propriété qui décide de tout ce fichier -- un
  // DÉFILEMENT (paint() seul, à scroll variable) ne le fait JAMAIS bouger.
  [[nodiscard]] uint32_t blocks_rebuilt_for_tests() const {
    return list_.blocks_rebuilt_for_tests();
  }
```

---

- [ ] **Étape 4 : le relancer et constater le succès**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_`

Puis les **cinq** retraits de discrimination, réellement faits, **dix fois chacun** (§16.3 :
une exécution unique ne distingue pas « discriminant » de « discriminant une fois sur deux ») :

```bash
# 1. `if (s.subtree >= rev) break;` dans touch()
#    -> web_dom_a_move_stops_early_at_the_common_ancestor : 6 pas au lieu de 4.
# 2. `b.built_at_cols != cols` dans rebuild()
#    -> web_paint_reading_mode_a_width_change_rebuilds_every_block : 0 bloc
#       rebati ET l.height() inchangee. LES DEUX assertions tombent.
# 3. `b.built_at_revision = doc.revision();` (l'estampille)
#    -> web_paint_reading_mode_a_second_pass_rebuilds_nothing : le compteur
#       double a chaque passe.
# 4. touch(ancien, ...) dans remove(), remplace par touch(child, ...)
#    -> web_dom_removing_a_child_marks_the_old_parent_not_the_child, ET le
#       differentiel a graine fixe.
# 5. `b.built_at_first != premier`
#    -> couvert par le differentiel seulement au J3 ; AU J2 CETTE GARDE N'EST
#       PAS DISCRIMINEE, et elle se DECLARE telle dans le rapport de tache
#       (§16.3) -- aucun producteur au J2 ne fait changer l'index d'un bloc,
#       l'arbre etant complet avant le premier rebuild() (§7.6).
for i in $(seq 10); do ./build-release/termos_tests web_dom_a_move; done
for i in $(seq 10); do ./build-release/termos_tests web_paint_reading_mode_a_width; done
```

⚠️ **Le compte de `propagation_steps_for_tests()` est un FAIT MESURÉ, pas une borne
approximative** : `CHECK_EQ(pas, size_t(4))` échoue si la remontée s'arrête trop tôt **comme**
si elle va trop loin. Ne jamais le relâcher en `CHECK(pas <= 6)` — c'est exactement la forme de
test complaisant que la borne de finesse existe pour interdire.

---

- [ ] **Étape 5 : commiter**

```bash
git add src/web/dom/document.hpp src/web/dom/document.cpp \
        src/web/dom/mutation.hpp src/web/dom/mutation.cpp \
        src/web/paint/reading_mode.cpp src/web/paint/display_list.hpp \
        src/web/engine/html_page.hpp \
        tests/test_web_dom.cpp tests/test_web_paint.cpp && \
git commit -m "feat(dom): la marque monotone, et un defilement qui ne rebatit rien

Rien n'est jamais efface : chaque consommateur garde SA ligne de flottaison,
donc il n'existe aucune methode de nettoyage, donc aucune seconde porte
d'ecriture sur Document.

La revision s'incremente PAR MUTATION et non par touch() -- le §9 de la spec
mettait l'increment dans touch(), ce qui rendait l'arret anticipe
inatteignable. touch() prend desormais la revision en parametre, et le
deplacement d'un noeud entre deux parents lui donne son seul producteur.

Une largeur changee rebatit TOUT : un changement de largeur n'est pas une
mutation du DOM, et le piloter par un vidage de la liste aurait donne un
ecran blanc au premier redimensionnement."
```

---

## Tâche 8 : le mode lecture complet — **la page se LIT**

**C'est le critère de fin annoncé du jalon.** À la fin de cette tâche, un fichier `.html` local
ouvert dans le Navigateur **se lit** : des titres soulignés d'un filet, des paragraphes repliés
sur les frontières de mots, des listes à puces et numérotées avec retrait suspendu, des
citations préfixées, du `pre` verbatim, des filets `hr`, des `br` qui coupent, et de l'emphase
qui se voit. La table du §10.3 est le contrat, et **chaque ligne de cette table a un cas**.

**Ce que cette tâche NE fait PAS.** La rangée `⟨script ignoré⟩` appartient à la **tâche 9**,
avec la suspension qui la justifie ; le clic sur `a[href]` à la **tâche 11**. Ici, `<a href>`
gagne son `attr::Underline` **permanent** et son `NodeId` dans `Segment::node` — c'est-à-dire
tout ce dont `link_at()` aura besoin, et rien de plus.

⚠️ **TROIS DÉCISIONS QUE LE §10.3 LAISSE OUVERTES, TRANCHÉES ICI, PARCE QU'UN IMPLÉMENTEUR LES
TRANCHERAIT AUTREMENT CHACUN DE SON CÔTÉ.**

1. **Le repli ASCII n'a AUCUN producteur au J2, et n'est donc PAS écrit.** Le §10.3 dit
   « `─` pleine largeur (`-` si `!profile.utf8`) ». **Le moteur n'a pas de profil de sortie** :
   `Viewport` (`wire.hpp:34`) ne porte ni `utf8` ni `Border`, et `grep -rn "profile" src/web/`
   ne rend **rien** — vérifié. Le filet est donc **toujours** `U+2500`, le préfixe de citation
   toujours `│ `, la puce toujours `• `. Le jour où le profil traversera le fil, la table le
   retrouvera — et ce paragraphe doit être retiré ce jour-là.
2. **LA RÈGLE DE L'INTERLIGNE, et pourquoi ce n'est pas « une rangée vide entre deux blocs »
   écrite naïvement.** Une rangée vide *de fin* fait que `<ul><li>a</ul><p>x` colle le
   paragraphe à la liste (le `<ul>` vient **avant** ses `<li>` dans l'ordre du document, donc sa
   rangée de fin arrive **avant** eux). Une rangée vide *de tête* inconditionnelle ouvre chaque
   document sur une ligne blanche. La règle qui tient est en **quatre clauses**, toutes locales
   au bloc :

   ```
   interligne(bloc) =  bloc n'est pas le premier de la liste            (built_at_first)
                    && le propriétaire n'est pas un <li>
                    && !(propriétaire est <ul>/<ol> ET un ancêtre est un <li>)
                    && (le bloc a au moins une rangée de contenu  ||  propriétaire <ul>/<ol>)
   ```

   La troisième clause empêche une ligne blanche **à l'intérieur** d'une liste imbriquée ; la
   quatrième donne au `<ul>` — qui n'a aucun contenu en ligne à lui — la rangée vide qui sépare
   la liste du paragraphe précédent. La première est **positionnelle**, et c'est pour elle que
   la tâche 7 a posé `Block::built_at_first`.
   ⚠️ **Écart déclaré au §10.3** : « une rangée vide **avant** » pour `h1`–`h6` n'est pas
   appliquée **en plus** — l'interligne uniforme la fournit déjà partout sauf en tête de
   document, où elle n'est pas souhaitable. Un titre en tête de document commence à la rangée 0.
3. **La tabulation dans `<pre>`.** Le §10.3 dit « espaces et retours à la ligne préservés
   verbatim » ; une tabulation n'est ni l'un ni l'autre, et `char_width('\t')` rend **0**
   (`render/width.hpp`) — une cellule portant une tabulation serait **invisible et
   insélectionnable**. Elle est donc développée jusqu'au multiple de 8 suivant, compté depuis
   le début du contenu du bloc. Les autres caractères de contrôle deviennent `U+FFFD`, **même
   convention que `page.cpp:12`**.

**Le partitionnement en blocs, dit une fois.** Un `Block` par **élément de bloc**, dans l'ordre
du document ; il contient le contenu **en ligne directement sous lui**, c'est-à-dire tout ce qui
n'est pas dans un descendant de bloc. `<div><p>a</p></div>` donne donc un bloc `div` **vide** et
un bloc `p` ; `<div>texte</div>` donne un bloc `div` qui porte « texte ». C'est ce qui réconcilie
« `div` est un bloc » (§10.3) et « l'élément inconnu est un conteneur transparent » (§7.4,
règle 5) **sans les opposer** : les deux suivent la même règle, et c'est le contenu qui décide.

**Fichiers :**
- Modifier : `src/web/paint/reading_mode.hpp` (`BlockContext`, `RowEmitter`, les helpers)
- Modifier : `src/web/paint/reading_mode.cpp` (la table du §10.3, en entier)
- Modifier : `src/web/paint/display_list.hpp` (`kNoSource`)
- Créer : `tests/vectors/lecture/titres.html`, `listes.html`, `citation.html`, `emphase.html`
- Créer : `tests/test_web_paint_golden.cpp`
- Créer : `tests/golden/web_lecture_titres.txt` + `.style.txt` *(et les six autres, générés)*
- Test : `tests/test_web_paint.cpp` *(cases ajoutés)*, `tests/test_web_paint_golden.cpp`

**Interfaces :**

- Consomme (tâche 2) : `paint::Segment`, `paint::RowLine`, `paint::Block`,
  `paint::DisplayList::{height, row, text_in_range, source_at, node_at,
  blocks_rebuilt_for_tests}`,
  `[[nodiscard]] Halt paint::ReadingModeBuilder::rebuild(const dom::Document&, uint16_t,
  Interrupt&, DisplayList&)`,
  `HtmlPage::paint(Grid&, uint32_t scroll, uint16_t rows) const`
- Consomme (tâche 3) : `web::HtmlPage::HtmlPage(std::string source,
  std::string_view charset_label, Url base)` — c'est la **tâche 3** qui insère le paramètre du
  milieu, pas la tâche 2
- Consomme (tâche 7) : `dom::Document::{revision, subtree_modified}`, `Block::built_at_first`,
  `DisplayList::{resize_owners, block_at, note_rebuilt, reindex}`,
  `HtmlPage::blocks_rebuilt_for_tests()`
- Consomme (tâche 6) : les six règles — l'arbre que le mode lecture descend
- Consomme (J1) : `sshos::Style{fg,bg,attrs}`, `sshos::attr::{Bold,Dim,Italic,Underline,Reverse}`
  (`render/cell.hpp:46-58`), `int sshos::char_width(char32_t)` (`render/width.hpp`),
  `size_t sshos::utf8_decode(std::string_view, size_t, char32_t&)`,
  `std::string sshos::encode_utf8(char32_t)` (`common/utf8.hpp`)
- Produit :
  - `inline constexpr size_t paint::kNoSource = static_cast<size_t>(-1);`
  - le rendu de **chaque ligne** de la table du §10.3, tel que les quatre goldens le figent
  - `tests/vectors/lecture/*.html` — les quatre fixtures, à 60×20

---

- [ ] **Étape 1 : écrire le test qui échoue**

Les cas unitaires, dans `tests/test_web_paint.cpp`. Les trois helpers en tête sont neufs.

```cpp
namespace {

// Analyse `src`, bâtit la liste d'affichage à `cols`, et GARDE les deux
// vivants : `Document` n'est ni copiable ni déplaçable (document.hpp), donc ce
// helper ne peut pas RENDRE un document -- il le CONTIENT.
class Lu {
 public:
  Lu(std::string_view src, uint16_t cols) {
    dom::Mutation mut(doc_);
    html::HtmlParser p(mut, doc_.root());
    p.append(src);
    p.close();
    Interrupt none;
    // Alimenté en entier puis clos, Interrupt libre : la seule issue est Done.
    // ⚠️ `ParseStatus::AwaitingScript` n'existe PAS avant la tâche 9 -- l'écrire
    // ici serait une erreur de compilation, pas une branche morte. ⚠️ **LA
    // TÂCHE 9 DOIT REVENIR SUR CE HELPER** : sans sa branche, un document à
    // `<script>` fait tourner cette boucle pour toujours.
    CHECK(p.pump(none) == html::ParseStatus::Done);
    Interrupt none2;
    CHECK(builder_.rebuild(doc_, cols, none2, list_) == Halt::Done);
  }
  [[nodiscard]] const paint::DisplayList& list() const { return list_; }
  [[nodiscard]] const dom::Document& doc() const { return doc_; }
 private:
  dom::Document doc_;
  paint::ReadingModeBuilder builder_;
  paint::DisplayList list_;
};

// Le texte d'une rangée, DÉCORATIONS COMPRISES, sans les espaces de fin.
std::string row_text(const paint::DisplayList& l, uint32_t y) {
  std::string out;
  if (y >= l.height()) return out;
  for (const paint::Segment& s : l.row(y).segments) out += s.text;
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

// Les attributs de la colonne x de la rangée y. `col_source` a UNE entrée par
// colonne peinte : c'est lui qui donne la largeur d'un segment, jamais
// text.size() -- un idéogramme fait deux colonnes pour trois octets.
uint16_t attrs_at(const paint::DisplayList& l, uint32_t y, uint16_t x) {
  if (y >= l.height()) return 0;
  uint16_t debut = 0;
  for (const paint::Segment& s : l.row(y).segments) {
    const uint16_t large = static_cast<uint16_t>(s.col_source.size());
    if (x < debut + large) return s.style.attrs;
    debut = static_cast<uint16_t>(debut + large);
  }
  return 0;
}

}  // namespace

// h1..h6 -- GRAS, et un filet PLEINE LARGEUR sous h1 et h2 SEULEMENT.
TEST(web_paint_reading_mode_headings_are_bold_and_h1_h2_get_a_rule) {
  Lu l("<h1>Titre</h1><p>corps</p><h3>Petit</h3><p>fin</p>", 10);
  CHECK_EQ(row_text(l.list(), 0), std::string("Titre"));
  CHECK_EQ(row_text(l.list(), 1), std::string("\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"
                                              "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"
                                              "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"
                                              "\xe2\x94\x80"));   // dix U+2500
  CHECK_EQ(row_text(l.list(), 2), std::string(""));               // l'interligne
  CHECK_EQ(row_text(l.list(), 3), std::string("corps"));
  CHECK_EQ(row_text(l.list(), 4), std::string(""));
  CHECK_EQ(row_text(l.list(), 5), std::string("Petit"));          // h3 : PAS de filet
  CHECK_EQ(row_text(l.list(), 6), std::string(""));
  CHECK_EQ(row_text(l.list(), 7), std::string("fin"));

  CHECK((attrs_at(l.list(), 0, 0) & sshos::attr::Bold) != 0);
  CHECK((attrs_at(l.list(), 5, 0) & sshos::attr::Bold) != 0);
  CHECK((attrs_at(l.list(), 3, 0) & sshos::attr::Bold) == 0);
}

// ul/ol -- le marqueur, le retrait de 2, ET LE RETRAIT SUSPENDU sur les
// rangées de continuation. C'est le retrait suspendu qui fait la différence
// entre une liste et un pavé.
TEST(web_paint_reading_mode_a_list_hangs_its_continuation_rows) {
  Lu l("<ul><li>alpha beta gamma</li><li>court</li></ul>", 12);
  CHECK_EQ(row_text(l.list(), 0), std::string("\xe2\x80\xa2 alpha"));   // « • alpha »
  CHECK_EQ(row_text(l.list(), 1), std::string("  beta gamma"));        // SUSPENDU
  CHECK_EQ(row_text(l.list(), 2), std::string("\xe2\x80\xa2 court"));

  Lu o("<ol><li>un</li><li>deux</li><li>trois</li></ol>", 12);
  CHECK_EQ(row_text(o.list(), 0), std::string("1. un"));
  CHECK_EQ(row_text(o.list(), 1), std::string("2. deux"));
  CHECK_EQ(row_text(o.list(), 2), std::string("3. trois"));
}

// L'IMBRICATION AJOUTE 2 PAR NIVEAU, et n'ouvre PAS de ligne blanche à
// l'intérieur de la liste (troisième clause de la règle de l'interligne).
TEST(web_paint_reading_mode_a_nested_list_indents_by_two_more) {
  Lu l("<p>avant</p><ul><li>a<ul><li>b</li></ul></li><li>c</li></ul><p>apres</p>", 20);
  CHECK_EQ(row_text(l.list(), 0), std::string("avant"));
  CHECK_EQ(row_text(l.list(), 1), std::string(""));                  // avant la liste
  CHECK_EQ(row_text(l.list(), 2), std::string("\xe2\x80\xa2 a"));
  CHECK_EQ(row_text(l.list(), 3), std::string("  \xe2\x80\xa2 b"));  // PAS de blanche
  CHECK_EQ(row_text(l.list(), 4), std::string("\xe2\x80\xa2 c"));
  CHECK_EQ(row_text(l.list(), 5), std::string(""));                  // avant le <p>
  CHECK_EQ(row_text(l.list(), 6), std::string("apres"));
}

// blockquote -- retrait de 2 et préfixe « │ » sur CHAQUE rangée, pas seulement
// la première : une citation dont seule la première ligne est marquée se
// confond avec un paragraphe indenté.
TEST(web_paint_reading_mode_a_blockquote_prefixes_every_row) {
  Lu l("<blockquote>alpha beta gamma delta</blockquote>", 14);
  CHECK_EQ(row_text(l.list(), 0), std::string("  \xe2\x94\x82 alpha beta"));
  CHECK_EQ(row_text(l.list(), 1), std::string("  \xe2\x94\x82 gamma delta"));
}

// pre -- VERBATIM, replié BRUTALEMENT à la colonne, JAMAIS TRONQUÉ.
// ⚠️ « jamais tronqué » est la moitié qui compte : le mode lecture ne perd
// jamais de contenu (question ouverte n° 4 du §18).
TEST(web_paint_reading_mode_pre_keeps_its_spaces_and_never_truncates) {
  Lu l("<pre>  deux espaces\nabcdefghij</pre>", 6);
  CHECK_EQ(row_text(l.list(), 0), std::string("  deux"));
  CHECK_EQ(row_text(l.list(), 1), std::string(" espac"));
  CHECK_EQ(row_text(l.list(), 2), std::string("es"));
  CHECK_EQ(row_text(l.list(), 3), std::string("abcdef"));
  CHECK_EQ(row_text(l.list(), 4), std::string("ghij"));

  // LA TABULATION va au multiple de 8 suivant -- une cellule portant un \t
  // serait invisible ET insélectionnable (char_width('\t') == 0).
  Lu t("<pre>a\tb</pre>", 20);
  CHECK_EQ(row_text(t.list(), 0), std::string("a       b"));
}

// br FORCE une rangée ; hr en REMPLIT une.
TEST(web_paint_reading_mode_br_forces_a_row_and_hr_fills_one) {
  Lu l("<p>a<br>b</p><hr><p>c</p>", 4);
  CHECK_EQ(row_text(l.list(), 0), std::string("a"));
  CHECK_EQ(row_text(l.list(), 1), std::string("b"));
  CHECK_EQ(row_text(l.list(), 2), std::string(""));
  CHECK_EQ(row_text(l.list(), 3),
           std::string("\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"));
  CHECK_EQ(row_text(l.list(), 4), std::string(""));
  CHECK_EQ(row_text(l.list(), 5), std::string("c"));
}

// L'EMPHASE, ET LE CHOIX DE `Reverse` POUR `code`.
// ⚠️ Reverse est LE SEUL attribut d'attr:: qui reste lisible sur TOUTES les
// profondeurs, Mono16 comprise, sans dépendre d'une couleur. `Dim` dirait
// « moins important », l'exact contraire de ce que du code veut dire.
TEST(web_paint_reading_mode_inline_styles_land_on_the_right_columns) {
  Lu l("<p>a<em>b</em><strong>c</strong><code>d</code><a href=\"x\">e</a>f</p>", 20);
  CHECK_EQ(row_text(l.list(), 0), std::string("abcdef"));
  CHECK_EQ(attrs_at(l.list(), 0, 0), uint16_t(0));
  CHECK_EQ(attrs_at(l.list(), 0, 1), sshos::attr::Italic);
  CHECK_EQ(attrs_at(l.list(), 0, 2), sshos::attr::Bold);
  CHECK_EQ(attrs_at(l.list(), 0, 3), sshos::attr::Reverse);
  CHECK_EQ(attrs_at(l.list(), 0, 4), sshos::attr::Underline);
  CHECK_EQ(attrs_at(l.list(), 0, 5), uint16_t(0));

  // LES ATTRIBUTS S'ACCUMULENT en descendant l'arbre : c'est ce que la cascade
  // fera au J4, obtenu ici par un OU sur les bits en descendant.
  Lu n("<p><a href=\"x\"><strong>g</strong></a></p>", 20);
  CHECK_EQ(attrs_at(n.list(), 0, 0),
           uint16_t(sshos::attr::Underline | sshos::attr::Bold));

  // LE NŒUD EST CELUI DU TEXTE, et link_at() remontera parent() jusqu'à
  // l'ancre -- c'est ce qui rend cliquable le <strong> DANS un <a> (§12).
  const dom::NodeId sous = n.list().node_at(0, 0);
  CHECK(sous.valid());
  CHECK(n.doc().kind(sous) == dom::NodeKind::Text);
}

// LES ESPACES SONT RÉDUITS PARTOUT SAUF DANS <pre> -- c'est la règle CSS
// `white-space: normal`, appliquée ici PAR ÉLÉMENT faute de cascade.
TEST(web_paint_reading_mode_collapses_whitespace_outside_pre) {
  Lu l("<p>  a \n\t b  </p>", 20);
  CHECK_EQ(row_text(l.list(), 0), std::string("a b"));
}

// CE QUI NE PEINT RIEN : <head> et ses enfants, <style>, <title>, les
// commentaires, le DOCTYPE.
TEST(web_paint_reading_mode_head_and_comments_paint_nothing) {
  Lu l("<!DOCTYPE html><title>T</title><style>p{}</style><!-- x --><p>seul</p>", 20);
  CHECK_EQ(l.list().height(), uint32_t(2));   // « seul » + son interligne de fin
  CHECK_EQ(row_text(l.list(), 0), std::string("seul"));
}

// ⚠️ CE N'EST PAS source.substr(a, b-a) : sur « <b>gras</b> » text_in_range()
// rend « gras », JAMAIS la balise, et les références de caractères y sont
// DÉJÀ résolues.
TEST(web_paint_text_in_range_skips_the_tags) {
  const std::string src = "<p>du <b>gras</b> ici &amp; la</p>";
  Lu l(src, 40);
  CHECK_EQ(l.list().text_in_range(0, src.size()), std::string("du gras ici & la"));
}

// LES COLONNES DE DÉCORATION N'ONT PAS DE SOURCE. Une puce, un préfixe de
// citation ou un filet ne SONT PAS dans le document : les rendre
// sélectionnables mettrait « • » et « │ » dans le presse-papiers.
TEST(web_paint_source_at_returns_nothing_on_a_decoration_column) {
  Lu l("<ul><li>texte</li></ul>", 20);
  CHECK(l.list().source_at(0, 0) == std::nullopt);   // la puce
  CHECK(l.list().source_at(1, 0) == std::nullopt);   // son espace
  CHECK(l.list().source_at(2, 0) != std::nullopt);   // le « t » de texte
}

// LE REPLI À TOUTES LES LARGEURS, PLANCHER COMPRIS : rien ne boucle, rien ne
// disparaît, et le contenu revient toujours entier par text_in_range().
TEST(web_paint_reading_mode_wraps_at_every_width_down_to_the_floor) {
  const std::string src =
      "<h1>T</h1><ul><li>alpha beta</li></ul><blockquote>gamma</blockquote>"
      "<pre>delta</pre><p>epsilon zeta</p>";
  for (uint16_t cols = 1; cols <= 24; ++cols) {
    Lu l(src, cols);
    CHECK(l.list().height() > 0);
    const std::string tout = l.list().text_in_range(0, src.size());
    // AUCUN CONTENU PERDU, à aucune largeur -- y compris au plancher, où le
    // retrait d'une citation est plus large que la rangée.
    CHECK(tout.find("alpha") != std::string::npos);
    CHECK(tout.find("delta") != std::string::npos);
    CHECK(tout.find("zeta") != std::string::npos);
  }
}
```

Puis les **goldens**, dans `tests/test_web_paint_golden.cpp`. Quatre documents en **60×20**.

```cpp
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "common/utf8.hpp"
#include "harness.hpp"
#include "render/width.hpp"
#include "web/engine/html_page.hpp"
#include "web/engine/interrupt.hpp"
#include "web/url/url.hpp"
#include "web/wire/wire.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

constexpr uint16_t kCols = 60;
constexpr uint16_t kRows = 20;

// TERMOS_GOLDEN_DIR / TERMOS_VECTORS_DIR d'abord, __FILE__ ensuite -- même
// raisonnement que tests/test_golden.cpp:38-56.
std::string dir_of(const char* var, const char* sous) {
  if (const char* d = std::getenv(var)) {
    std::string p = d;
    if (!p.empty()) { if (p.back() != '/') p.push_back('/'); return p; }
  }
  std::string p = __FILE__;
  p.resize(p.rfind('/') + 1);
  return p + sous;
}

std::string read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string dump_text(const Grid& g) {
  std::string out;
  for (uint16_t y = 0; y < kRows; ++y) {
    for (const WireRow& row : g.rows_data) {
      if (row.y != y) continue;
      for (const WireRun& run : row.runs)
        for (uint16_t k = 0; k < run.count; ++k) out += encode_utf8(run.ch);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    out += '\n';
  }
  return out;
}

// LA COUCHE DE STYLE, DANS UN FICHIER SÉPARÉ DU TEXTE (§16.2) : un chiffre en
// base 32 par colonne, valeur de (attrs & 0x1F) -- Bold 1, Dim 2, Italic 4,
// Underline 8, Reverse 16 (render/cell.hpp:46-51). Un seul caractère par
// colonne, donc un diff qui s'aligne sur le fichier de texte, ET une valeur
// EXACTE plutôt qu'un « ? » sur les combinaisons.
// ⚠️ LES COULEURS N'Y SONT PAS, et c'est vérifié SÉPARÉMENT par une assertion
// du cas : au J2 le mode lecture n'en pose aucune. Le jour où il en posera,
// ce fichier gagne une seconde couche -- et ce paragraphe doit être retiré.
char base32(uint16_t v) {
  const uint16_t k = v & 0x1F;
  return k < 10 ? char('0' + k) : char('a' + (k - 10));
}

std::string dump_style(const Grid& g, const char* file, int line) {
  std::string out = "# attrs & 0x1F en base 32 : Bold 1, Dim 2, Italic 4, Underline 8, Reverse 16\n";
  for (uint16_t y = 0; y < kRows; ++y) {
    std::string ligne;
    for (const WireRow& row : g.rows_data) {
      if (row.y != y) continue;
      for (const WireRun& run : row.runs) {
        if (run.fg != Color::def() || run.bg != Color::def()) {
          th::fail(file, line, "le mode lecture a pose une couleur : la couche"
                               " de style du golden ne la porte pas");
        }
        const int w = char_width(run.ch) == 0 ? 1 : char_width(run.ch);
        for (uint16_t k = 0; k < run.count; ++k)
          for (int c = 0; c < w; ++c) ligne += base32(run.attrs);
      }
    }
    while (!ligne.empty() && ligne.back() == '0') ligne.pop_back();
    out += ligne;
    out += '\n';
  }
  return out;
}

// Imprime la différence AVANT de régénérer : une régénération silencieuse
// transforme n'importe quelle régression en nouvelle vérité.
void compare(const std::string& name, const char* suffix, const std::string& got,
             const char* file, int line) {
  const std::string path = dir_of("TERMOS_GOLDEN_DIR", "golden/") + name + suffix;
  const std::string want = read_file(path);
  if (want == got) return;
  std::vector<std::string> a, b;
  std::istringstream ia(want), ib(got);
  std::string l;
  while (std::getline(ia, l)) a.push_back(l);
  while (std::getline(ib, l)) b.push_back(l);
  std::printf("  golden %s :\n", path.c_str());
  const size_t n = a.size() > b.size() ? a.size() : b.size();
  for (size_t i = 0; i < n; ++i) {
    const std::string av = i < a.size() ? a[i] : std::string("<absente>");
    const std::string bv = i < b.size() ? b[i] : std::string("<absente>");
    if (av == bv) continue;
    std::printf("    %zu - |%s|\n", i, av.c_str());
    std::printf("    %zu + |%s|\n", i, bv.c_str());
  }
  if (std::getenv("UPDATE_GOLDEN") != nullptr) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << got;
    return;
  }
  th::fail(file, line, "golden " + path);
}

void run(const char* fixture, const char* name, const char* file, int line) {
  const std::string src =
      read_file(dir_of("TERMOS_VECTORS_DIR", "vectors/") + "lecture/" + fixture);
  // ⚠️ LA FIXTURE DOIT EXISTER : un golden bâti sur un fichier vide est un
  // golden de rien, et il passe au vert pour toujours.
  if (src.empty()) {
    th::fail(file, line, std::string("fixture vide ou absente : ") + fixture);
    return;
  }
  HtmlPage page(src, "utf-8", *parse_url("file:///lecture.html"));
  Interrupt none;
  if (page.layout(kCols, none) != Halt::Done) {
    th::fail(file, line, "layout interrompu sans Interrupt armee");
    return;
  }
  Grid g;
  page.paint(g, 0, kRows);
  compare(name, ".txt", dump_text(g), file, line);
  compare(name, ".style.txt", dump_style(g, file, line), file, line);
}

}  // namespace

TEST(web_paint_golden_titres)   { run("titres.html",   "web_lecture_titres",   __FILE__, __LINE__); }
TEST(web_paint_golden_listes)   { run("listes.html",   "web_lecture_listes",   __FILE__, __LINE__); }
TEST(web_paint_golden_citation) { run("citation.html", "web_lecture_citation", __FILE__, __LINE__); }
TEST(web_paint_golden_emphase)  { run("emphase.html",  "web_lecture_emphase",  __FILE__, __LINE__); }
```

Et les quatre fixtures. Elles sont **écrites pour tenir en 20 rangées à 60 colonnes** et pour
que chaque ligne de la table du §10.3 apparaisse dans **au moins une** d'entre elles.

`tests/vectors/lecture/titres.html` :

```html
<!DOCTYPE html>
<html lang="fr"><head><meta charset="utf-8"><title>Titres</title></head>
<body>
<h1>Le premier titre</h1>
<p>Un paragraphe assez long pour etre replie sur les frontieres de mots a
soixante colonnes, ce qui est exactement le but.</p>
<h2>Un titre de deuxieme rang</h2>
<p>Court.</p>
<h3>Et un troisieme, sans filet</h3>
<p>Fin.</p>
</body></html>
```

`tests/vectors/lecture/listes.html` :

```html
<!DOCTYPE html>
<html><head><title>Listes</title></head>
<body>
<p>Avant la liste.</p>
<ul>
<li>Un element assez long pour deborder sur une seconde rangee et montrer
le retrait suspendu.</li>
<li>Court
<ul><li>Imbrique</li><li>Encore</li></ul>
</ul>
<ol><li>Premier</li><li>Deuxieme</li><li>Troisieme</li></ol>
<p>Apres la liste.</p>
</body></html>
```

`tests/vectors/lecture/citation.html` :

```html
<!DOCTYPE html>
<html><head><title>Citation</title></head>
<body>
<blockquote>Une citation assez longue pour occuper deux rangees et montrer
que le prefixe est pose sur chacune d'elles.</blockquote>
<hr>
<pre>  indente
	tabule
sans_espace_du_tout_mais_vraiment_tres_long_pour_deborder</pre>
<p>Une ligne<br>coupee par un br.</p>
</body></html>
```

`tests/vectors/lecture/emphase.html` :

```html
<!DOCTYPE html>
<html><head><title>Emphase</title><style>p { color: red }</style></head>
<body>
<!-- ce commentaire ne doit rien peindre -->
<p>Du texte <em>en italique</em>, du <strong>gras</strong>, du
<code>code(x)</code>, et un <a href="autre.html">lien souligne</a>.</p>
<p>Un <a href="autre.html">lien qui contient du <strong>gras</strong></a>
cumule les deux attributs.</p>
<p>Un element <inconnu>inconnu</inconnu> est un conteneur transparent.</p>
</body></html>
```

---

- [ ] **Étape 2 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_paint`

Attendu : les cas unitaires échouent sur le rendu — le mode lecture de la tâche 2 ne connaît
que `<p>` :

```
  FAIL tests/test_web_paint.cpp:NNN  CHECK_EQ(row_text(l.list(), 0), std::string("Titre"))
       obtenu = ""
       attendu = "Titre"
  FAIL tests/test_web_paint.cpp:NNN  CHECK_EQ(row_text(l.list(), 0), "• alpha")
       obtenu = "alpha beta"
       attendu = "\xe2\x80\xa2 alpha"
```

et les quatre goldens échouent avec le diff **complet** imprimé — la référence n'existe pas
encore, `read_file()` rend `""`, donc chaque rangée sort en `- |<absente>|` / `+ |…|`.

⚠️ **Ne PAS régénérer les goldens à cette étape.** Un golden posé avant l'implémentation grave
le rendu d'un mode lecture qui ne sait rien faire.

---

- [ ] **Étape 3 : l'implémentation minimale**

`src/web/paint/display_list.hpp`, une constante :

```cpp
// LA COLONNE SANS SOURCE. `col_source` garde son invariant -- UNE entrée par
// colonne réellement peinte (§10.1) -- mais une puce, un préfixe de citation,
// un filet ou un retrait ne SONT PAS dans le document. Les rendre
// sélectionnables mettrait « • » et « │ » dans le presse-papiers de
// l'utilisateur, et source_at() rendrait un décalage qui ne désigne rien.
// source_at() rend nullopt dessus, text_in_range() les saute.
// Cas : web_paint_source_at_returns_nothing_on_a_decoration_column
inline constexpr size_t kNoSource = static_cast<size_t>(-1);
```

`src/web/paint/reading_mode.hpp` :

```cpp
// LE CONTEXTE HÉRITÉ d'un bloc : ce que la cascade fera au J4, calculé ici par
// une remontée de dom::Document::parent(). Il n'est stocké NULLE PART entre
// deux reconstructions -- il se recalcule, et c'est ce qui évite un second
// état à invalider.
struct BlockContext {
  uint16_t indent = 0;        // colonnes de retrait (2 par ul/ol/blockquote)
  std::string prefix;         // « │ » par niveau de blockquote
  std::string marker;         // « • » ou « 3. » sur la PREMIÈRE rangée d'un <li>
  bool pre = false;
  bool leading_blank = false; // la règle de l'interligne, quatre clauses
  uint16_t attrs = 0;         // Bold pour h1..h6
  bool rule_under = false;    // h1 et h2 seulement
  bool fill_rule = false;     // <hr> : la rangée EST le filet
};

class ReadingModeBuilder {
 public:
  [[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols,
                             Interrupt& in, DisplayList& out);

 private:
  // ⚠️ IL N'Y A PAS DE `is_block()` NI DE `is_skipped()` MEMBRES. Une première
  // rédaction les déclarait ici et définissait à la place les fonctions LIBRES
  // `is_block_name()` / `is_skipped_name()` dans l'espace anonyme du .cpp :
  // deux méthodes nées sans appelant NI CORPS, c'est-à-dire le défaut du projet
  // aggravé d'une erreur d'édition de liens. Les deux inventaires vivent dans
  // le .cpp, libres, et rien ne les déclare ici.
  [[nodiscard]] static std::vector<dom::NodeId> block_owners(const dom::Document& doc);
  [[nodiscard]] static BlockContext context_of(const dom::Document& doc, dom::NodeId owner,
                                               bool premier);
  [[nodiscard]] Halt build_block(const dom::Document& doc, dom::NodeId owner, uint16_t cols,
                                 bool premier, Interrupt& in, Block& out) const;
  // Descend le contenu EN LIGNE directement sous `n` : les descendants de BLOC
  // ne sont pas traversés, ils ont leur propre bloc.
  Halt walk_inline(const dom::Document& doc, dom::NodeId n, sshos::Style st,
                   RowEmitter& em, Interrupt& in) const;
};
```

Les inventaires et la partition, dans `reading_mode.cpp` :

```cpp
namespace {

// ⚠️ RECOPIÉ DE `web/html/tree_builder.cpp` (tâche 6), ET C'EST OBLIGATOIRE,
// PAS UN OUBLI D'EXTRACTION : l'original y vit dans un espace de noms ANONYME,
// donc invisible d'une autre unité de traduction, et l'EXPORTER créerait
// l'arête `web/paint -> web/html`, que `couches.py` interdit (§4.3, onzième
// arête). Trois lignes recopiées contre une arête interdite : la copie gagne.
[[nodiscard]] bool is_heading(std::string_view n) {
  return n.size() == 2 && n[0] == 'h' && n[1] >= '1' && n[1] <= '6';
}

// ⚠️ MÊME VALEUR ET MÊME RAISON QUE `kScanChunk` de `web/engine/page.cpp:79`,
// et recopiée pour la même raison : elle y vit dans un espace de noms anonyme,
// et `web/paint -> web/engine` n'autorise que `interrupt.hpp` et `halt.hpp`
// (règle R-C1). C'est le second grain de l'interruption, celui qui borne un
// <pre> de 8 Mio -- UN bloc, UNE rangée, donc ININTERRUPTIBLE sans lui.
inline constexpr size_t kScanChunk = 4096;

// LES ÉLÉMENTS EN LIGNE que le §10.3 nomme, plus ceux qui entrent dans l'arbre
// sans peindre de boîte (`img` au J6, `meta`/`link`/`base` jamais).
// ⚠️ C'EST UNE LISTE POSITIVE, ET C'EST LA SEULE FORME QUI TIENT. Une première
// rédaction écrivait `is_block_name(n) = … || is_unknown(n)` avec un
// `is_unknown()` que personne ne définissait : un inventaire NÉGATIF aurait dû
// énumérer tout ce qui n'est pas inconnu, c'est-à-dire se recopier lui-même à
// l'envers, et il aurait divergé au premier élément ajouté.
[[nodiscard]] bool is_inline_name(std::string_view n) {
  return n == "a" || n == "em" || n == "i" || n == "strong" || n == "b" ||
         n == "code" || n == "kbd" || n == "samp" || n == "span" || n == "br" ||
         n == "img" || n == "meta" || n == "link" || n == "base" || n == "wbr";
}

// CE QUI NE PEINT RIEN : <head> et TOUT ce qu'il contient, plus <style>,
// <title>, <script> et <textarea> où qu'ils soient. Leur contenu a été
// tokenisé en RAWTEXT/RCDATA (tâche 6) ; il n'est simplement pas peint.
// ⚠️ <script> EST ICI AU J2 ET IL EN SORT À LA TÂCHE 9, où il gagne sa rangée
// « ⟨script ignoré⟩ ». CE COMMENTAIRE DOIT ÊTRE RETIRÉ CE JOUR-LÀ.
[[nodiscard]] bool is_skipped_name(std::string_view n) {
  return n == "head" || n == "style" || n == "title" || n == "script" ||
         n == "textarea" || n == "noscript";
}

// LES ÉLÉMENTS DE BLOC du §10.3 : TOUT ce qui n'est ni en ligne ni écarté.
// ⚠️ DÉFINIE APRÈS LES DEUX INVENTAIRES QU'ELLE LIT, et l'ordre n'est pas
// cosmétique : à portée d'espace de noms, un nom doit être déclaré avant
// d'être utilisé.
// `div` et l'élément INCONNU en sont, et ce n'est pas une contradiction avec
// « conteneur transparent » (§7.4, règle 5) : c'est la MÊME règle -- un bloc
// porte le contenu EN LIGNE directement sous lui, donc un <div> qui ne
// contient que des <p> produit un bloc VIDE et ses enfants produisent les
// leurs. « Transparent » qualifie l'IMBRICATION, pas le découpage en blocs.
[[nodiscard]] bool is_block_name(std::string_view n) {
  return !is_inline_name(n) && !is_skipped_name(n);
}

[[nodiscard]] bool is_list(std::string_view n) { return n == "ul" || n == "ol"; }

// LES QUATRE ATTRIBUTS EN LIGNE du §10.3, et rien d'autre.
[[nodiscard]] uint16_t inline_attr(std::string_view n) {
  if (n == "em" || n == "i") return sshos::attr::Italic;
  if (n == "strong" || n == "b") return sshos::attr::Bold;
  if (n == "code" || n == "kbd" || n == "samp") return sshos::attr::Reverse;
  return 0;
}

}  // namespace

// LA PARTITION : un bloc par élément de bloc, dans l'ordre du document,
// depuis <body>. C'est le MÊME découpage qu'une boîte de bloc au J4 -- ce
// n'est donc PAS une structure du J2 à jeter (question ouverte n° 3, §18).
std::vector<dom::NodeId> ReadingModeBuilder::block_owners(const dom::Document& doc) {
  std::vector<dom::NodeId> out;
  const dom::NodeId body = doc.body();
  if (!body.valid()) return out;                 // ne peut pas arriver : règle 1
  std::vector<dom::NodeId> pile{body};
  while (!pile.empty()) {
    const dom::NodeId n = pile.back();
    pile.pop_back();
    // Les enfants sont empilés à l'envers pour ressortir dans l'ordre.
    std::vector<dom::NodeId> enfants;
    for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
      if (doc.kind(*c) != dom::NodeKind::Element) continue;
      const std::string_view nom = *doc.local_name(*c);
      if (is_skipped_name(nom)) continue;
      enfants.push_back(*c);
    }
    for (size_t i = enfants.size(); i > 0; --i) {
      const dom::NodeId e = enfants[i - 1];
      if (is_block_name(*doc.local_name(e))) out.push_back(e);
      pile.push_back(e);
    }
  }
  // ⚠️ `body` LUI-MÊME EST UN PROPRIÉTAIRE, en tête : c'est lui qui porte le
  // texte nu d'un document sans balise (« hello »), et sans lui ce document
  // ne peindrait RIEN.
  out.insert(out.begin(), body);
  return out;
}
```

⚠️ **La pile est explicite, jamais une récursion** : `kMaxNodes` vaut 2²⁰ et un document
hostile fait de 2²⁰ `<div>` imbriqués débordait la pile d'appel — un plantage du moteur sur une
entrée venue d'Internet, exactement ce que `kMaxNodes` existe pour empêcher.

Le contexte hérité :

```cpp
BlockContext ReadingModeBuilder::context_of(const dom::Document& doc, dom::NodeId owner,
                                            bool premier) {
  BlockContext ctx;
  const std::string_view nom = *doc.local_name(owner);

  if (is_heading(nom)) {
    ctx.attrs |= sshos::attr::Bold;
    ctx.rule_under = (nom == "h1" || nom == "h2");
  }
  if (nom == "pre") ctx.pre = true;
  if (nom == "hr") ctx.fill_rule = true;

  // LE MARQUEUR D'UN <li> : « • » sous ul, « N. » sous ol, N compté parmi les
  // <li> FRÈRES. Le compte se refait à chaque reconstruction plutôt que d'être
  // gardé : un compteur mémorisé serait un second état à invalider, et la
  // marque monotone ne le couvre pas.
  if (nom == "li") {
    const std::optional<dom::NodeId> parent = doc.parent(owner);
    const bool ordonnee = parent && doc.local_name(*parent) &&
                          *doc.local_name(*parent) == "ol";
    if (ordonnee) {
      uint32_t rang = 0;
      for (std::optional<dom::NodeId> c = doc.first_child(*parent); c;
           c = doc.next_sibling(*c)) {
        if (doc.kind(*c) == dom::NodeKind::Element && *doc.local_name(*c) == "li") ++rang;
        if (*c == owner) break;
      }
      ctx.marker = std::to_string(rang) + ". ";
    } else {
      ctx.marker = "• ";
    }
  }

  // LE RETRAIT ET LE PRÉFIXE, par remontée : 2 colonnes par ul/ol/blockquote,
  // et « │ » par blockquote. La remontée s'arrête à <body>.
  bool dans_li = false;
  for (std::optional<dom::NodeId> a = doc.parent(owner); a; a = doc.parent(*a)) {
    const std::optional<std::string_view> an = doc.local_name(*a);
    if (!an) break;
    if (*an == "body" || *an == "html") break;
    if (*an == "li") dans_li = true;
    if (is_list(*an)) ctx.indent = static_cast<uint16_t>(ctx.indent + 2);
    if (*an == "blockquote") {
      ctx.indent = static_cast<uint16_t>(ctx.indent + 2);
      ctx.prefix = "│ " + ctx.prefix;
    }
  }
  if (nom == "blockquote") { ctx.indent = static_cast<uint16_t>(ctx.indent + 2);
                             ctx.prefix += "│ "; }
  // Un <li> ne s'indente pas DEUX fois : la remontée a déjà compté son <ul>.

  // LA RÈGLE DE L'INTERLIGNE, ses quatre clauses, dans l'ordre.
  ctx.leading_blank = !premier && nom != "li" && !(is_list(nom) && dans_li);
  // La quatrième clause -- « le bloc a au moins une rangée de contenu OU le
  // propriétaire est une liste » -- se décide APRÈS la construction, dans
  // build_block() : elle a besoin du nombre de rangées produites.
  return ctx;
}
```

L'émetteur de rangées. **C'est lui qui porte le repli, le retrait suspendu, le préfixe et la
réduction des espaces** — pas l'appelant, qui ne fait que lui pousser des points de code.

```cpp
// L'ÉMETTEUR. Il reçoit des points de code UN PAR UN, avec leur style, leur
// nœud et leur décalage source, et il fabrique les rangées.
//
// ⚠️ IL NE GARDE JAMAIS PLUS QU'UN MOT EN MÉMOIRE. Un tampon d'une rangée
// entière de décalages serait déjà 8 octets par colonne ; un tampon de tout le
// contenu du bloc serait 40 octets par point de code, soit 320 Mio sur le
// <pre> de 8 Mio que le §10.2 nomme explicitement. Le mot est la seule unité
// qu'un repli sur frontière de mots oblige à retenir.
class RowEmitter {
 public:
  RowEmitter(uint16_t cols, const BlockContext& ctx, Block& out)
      : cols_(cols == 0 ? 1 : cols), ctx_(ctx), out_(out) {}

  void put(char32_t cp, size_t src, const sshos::Style& st, dom::NodeId node) {
    if (ctx_.pre) {
      if (cp == U'\n') { close_row(); return; }
      if (cp == U'\t') {                       // au multiple de 8 SUIVANT
        open_row();
        do { push(U' ', kNoSource, sshos::Style{}, dom::kNullNode); }
        while ((col_ - start_col_) % 8 != 0);
        return;
      }
      open_row();
      const int w = char_width(cp) == 0 ? 1 : char_width(cp);
      const char32_t vu = char_width(cp) == 0 && cp != U' ' ? U'�' : cp;
      if (col_ + w > cols_) { close_row(); open_row(); }   // BRUTAL, jamais tronqué
      push(vu, src, st, node);
      return;
    }
    if (is_html_space(cp)) { flush_word(); pending_space_ = has_content(); return; }
    word_.push_back(Ch{cp, src, st, node});
    word_cells_ = static_cast<uint16_t>(word_cells_ + (char_width(cp) < 1 ? 0 : char_width(cp)));
  }

  void hard_break() { flush_word(); open_row(); close_row(); pending_space_ = false; }

  void fill(char32_t cp) {                     // <hr>, et le filet des h1/h2
    open_row();
    while (col_ < cols_) push(cp, kNoSource, sshos::Style{}, dom::kNullNode);
    close_row();
  }

  void finish() { flush_word(); if (open_) close_row(); }

  [[nodiscard]] uint32_t rows_produites() const { return produites_; }

 private:
  struct Ch { char32_t cp; size_t src; sshos::Style st; dom::NodeId node; };

  [[nodiscard]] bool has_content() const { return open_ ? col_ > start_col_ : !word_.empty(); }

  // LE RETRAIT SUSPENDU : le marqueur ne va que sur la PREMIÈRE rangée ; les
  // suivantes reçoivent sa largeur EN ESPACES. C'est ce qui distingue une
  // liste d'un pavé -- sans lui, la continuation revient à la colonne 0 et la
  // puce ne veut plus rien dire.
  void open_row() {
    if (open_) return;
    open_ = true;
    row_ = RowLine{};
    col_ = 0;
    for (uint16_t i = 0; i < ctx_.indent; ++i) push_deco(U' ');
    for (size_t p = 0; p < ctx_.prefix.size();) {
      char32_t cp = 0;
      p += utf8_decode(ctx_.prefix, p, cp);
      push_deco(cp);
    }
    if (!ctx_.marker.empty()) {
      if (premiere_) {
        for (size_t p = 0; p < ctx_.marker.size();) {
          char32_t cp = 0;
          p += utf8_decode(ctx_.marker, p, cp);
          push_deco(cp);
        }
      } else {
        for (int i = 0; i < text_cells(ctx_.marker); ++i) push_deco(U' ');
      }
    }
    start_col_ = col_;
    premiere_ = false;
  }

  void close_row() {
    open_row();                       // une rangée vide reste une RANGÉE
    out_.rows.push_back(std::move(row_));
    ++produites_;
    open_ = false;
  }

  void push_deco(char32_t cp) { push(cp, kNoSource, sshos::Style{}, dom::kNullNode); }

  // LES SEGMENTS SE FERMENT SUR UN CHANGEMENT DE STYLE OU DE NŒUD, jamais sur
  // un nombre de caractères : c'est ce qui garde `Segment::node` utilisable
  // par node_at() et par link_at().
  void push(char32_t cp, size_t src, const sshos::Style& st, dom::NodeId node) {
    const int w = char_width(cp);
    if (w == 0) return;                        // marque combinante : non représentable
    if (col_ + w > cols_) return;              // garde-fou : déjà borné par l'appelant
    if (row_.segments.empty() || !(row_.segments.back().style == st) ||
        !(row_.segments.back().node == node)) {
      row_.segments.push_back(Segment{"", st, {}, node});
    }
    Segment& s = row_.segments.back();
    s.text += encode_utf8(cp);
    // UNE ENTRÉE PAR COLONNE PEINTE, ni plus ni moins : un glyphe pleine
    // chasse en pose DEUX, avec le même décalage source.
    for (int i = 0; i < w; ++i) s.col_source.push_back(src);
    col_ = static_cast<uint16_t>(col_ + w);
  }

  void flush_word() {
    if (word_.empty()) return;
    const uint16_t espace = pending_space_ ? 1 : 0;
    if (open_ && col_ + espace + word_cells_ > cols_) close_row();
    open_row();
    if (pending_space_ && col_ > start_col_) push_deco(U' ');
    pending_space_ = false;
    for (const Ch& c : word_) {
      const int w = char_width(c.cp) == 0 ? 1 : char_width(c.cp);
      // LE MOT PLUS LARGE QUE LA RANGÉE EST COUPÉ, jamais perdu : c'est le cas
      // dégénéré de wrap_line() (page.cpp), et la même réponse.
      if (col_ + w > cols_) { close_row(); open_row(); }
      push(char_width(c.cp) == 0 ? U'�' : c.cp, c.src, c.st, c.node);
    }
    word_.clear();
    word_cells_ = 0;
  }

  uint16_t cols_;
  const BlockContext& ctx_;
  Block& out_;
  RowLine row_;
  std::vector<Ch> word_;
  uint16_t col_ = 0, start_col_ = 0, word_cells_ = 0;
  uint32_t produites_ = 0;
  bool open_ = false, premiere_ = true, pending_space_ = false;
};
```

La descente en ligne et la construction d'un bloc :

```cpp
// LE CONTENU EN LIGNE DIRECTEMENT SOUS `n`. Les descendants de BLOC ne sont
// PAS traversés : ils ont leur propre Block, et les traverser ici peindrait
// leur texte DEUX FOIS.
Halt ReadingModeBuilder::walk_inline(const dom::Document& doc, dom::NodeId n,
                                     sshos::Style st, RowEmitter& em, Interrupt& in) const {
  for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
    const std::optional<dom::NodeKind> k = doc.kind(*c);
    if (!k) continue;
    if (*k == dom::NodeKind::Text) {
      const std::string_view d = *doc.data(*c);
      const dom::SourceSpan sp = doc.span(*c).value_or(dom::SourceSpan{});
      size_t p = 0;
      size_t depuis = 0;                  // consultations depuis le dernier poll
      while (p < d.size()) {
        char32_t cp = 0;
        const size_t pris = utf8_decode(d, p, cp);
        // ⚠️ LE DÉCALAGE EST CELUI DU NŒUD PLUS L'INDICE DANS SES DONNÉES,
        // BORNÉ PAR LA FIN DE SON ÉTENDUE. C'est exact tant que le texte ne
        // contient pas de référence de caractère (le cas de loin le plus
        // fréquent), et MONOTONE sinon -- jamais faux, jamais hors du nœud.
        // Un décalage par point de code exigerait un tableau parallèle dans
        // le DOM ; il arrive avec la sélection, au J4.
        const size_t src = sp.begin + p < sp.end ? sp.begin + p : (sp.end ? sp.end - 1 : 0);
        em.put(cp, src, st, *c);
        p += pris;
        // LE SECOND GRAIN DE L'INTERRUPTION : par bloc de kScanChunk glyphes
        // À L'INTÉRIEUR d'une rangée -- sans lui, un <pre> de 8 Mio est UN
        // bloc et UNE rangée, donc ININTERRUPTIBLE.
        if (++depuis >= kScanChunk) {
          depuis = 0;
          in.poll();
          if (in.stopped()) return Halt::Stopped;
        }
      }
      continue;
    }
    if (*k != dom::NodeKind::Element) continue;      // commentaire, DOCTYPE : rien
    const std::string_view nom = *doc.local_name(*c);
    if (is_skipped_name(nom)) continue;
    if (nom == "br") { em.hard_break(); continue; }
    if (is_block_name(nom)) continue;                // il a son propre Block
    sshos::Style fils = st;
    fils.attrs = static_cast<uint16_t>(fils.attrs | inline_attr(nom));
    // a[href] : SOULIGNÉ EN PERMANENCE (§12 du maître, règle 4 -- `:hover` est
    // impossible et ne le sera jamais).
    if (nom == "a" && doc.attr(*c, "href")) fils.attrs |= sshos::attr::Underline;
    if (walk_inline(doc, *c, fils, em, in) == Halt::Stopped) return Halt::Stopped;
  }
  return Halt::Done;
}

Halt ReadingModeBuilder::build_block(const dom::Document& doc, dom::NodeId owner,
                                     uint16_t cols, bool premier, Interrupt& in,
                                     Block& out) const {
  const BlockContext ctx = context_of(doc, owner, premier);
  const std::string_view nom = *doc.local_name(owner);

  RowEmitter em(cols, ctx, out);
  if (ctx.fill_rule) {                       // <hr>
    em.fill(U'─');
  } else {
    sshos::Style st;
    st.attrs = ctx.attrs;
    if (walk_inline(doc, owner, st, em, in) == Halt::Stopped) return Halt::Stopped;
    em.finish();
    if (ctx.rule_under && em.rows_produites() > 0) em.fill(U'─');
  }

  // LA QUATRIÈME CLAUSE DE L'INTERLIGNE, décidée ici parce qu'elle a besoin du
  // nombre de rangées : un <div> qui ne fait que contenir des <p> ne doit PAS
  // ouvrir une ligne blanche, mais un <ul>, qui n'a jamais de contenu à lui,
  // DOIT porter celle qui sépare la liste du paragraphe précédent.
  if (ctx.leading_blank && (!out.rows.empty() || is_list(nom))) {
    BlockContext vide;                       // une rangée vide N'A PAS de préfixe
    Block tampon;
    RowEmitter blanc(cols, vide, tampon);
    blanc.hard_break();
    out.rows.insert(out.rows.begin(), tampon.rows.begin(), tampon.rows.end());
  }
  return Halt::Done;
}
```

⚠️ **`build_block()` n'estampille rien** : les trois estampilles (`built_at_revision`,
`built_at_cols`, `built_at_first`) sont posées par `rebuild()` **après** un retour `Done`, et
c'est ce qui fait qu'un bloc interrompu **reste périmé** et sera refait. Les poser ici graverait
une rangée manquante pour toujours (tâche 7).

⚠️ **`text_in_range()` et `source_at()` n'ont pas à changer** : ils lisent `col_source`, qui
porte désormais `kNoSource` sur les décorations. Les deux gagnent **une ligne** —
`if (off == kNoSource) continue;` dans le premier, `if (off == kNoSource) return std::nullopt;`
dans le second — et rien d'autre.

---

- [ ] **Étape 4 : le relancer et constater le succès**

```bash
cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_paint
```

Les cas unitaires doivent passer **avant** de toucher aux goldens. Puis, et **seulement** puis :

```bash
UPDATE_GOLDEN=1 ./build-release/termos_tests web_paint_golden
```

⚠️ **Le diff est imprimé AVANT la régénération, toujours** — sans ça `UPDATE_GOLDEN=1`
transforme n'importe quelle régression en nouvelle vérité sans que personne n'ait rien vu
passer. **Lire les quatre fichiers `.txt` produits, ligne par ligne, et vérifier les huit points
suivants avant de les commiter :**

1. `web_lecture_titres.txt` — le titre commence à la **rangée 0** (pas de blanche en tête) ;
   la rangée 1 est faite de **soixante** `─` ; `h3` n'a **pas** de filet ; il y a **exactement
   une** rangée vide entre chaque bloc.
2. `web_lecture_titres.style.txt` — la rangée 0 est faite de `1` (Bold) sur la largeur du titre
   et de rien après ; la rangée du paragraphe est vide (que des `0`, donc élaguée).
3. `web_lecture_listes.txt` — la continuation du premier `<li>` commence colonne **2**, sous le
   texte et non sous la puce ; la liste imbriquée est à **2** de plus ; **aucune** ligne blanche
   entre `Court` et `Imbrique` ; `1.`, `2.`, `3.` se suivent.
4. `web_lecture_citation.txt` — `│ ` est présent sur les **deux** rangées de la citation ; le
   `<pre>` garde ses deux espaces de tête ; la tabulation amène à la colonne 8 ; la longue ligne
   est **coupée**, jamais élidée par un `…`.
5. `web_lecture_citation.txt` — la ligne coupée par `<br>` occupe bien **deux** rangées.
6. `web_lecture_emphase.style.txt` — `4` sous « en italique », `1` sous « gras », `g` (16) sous
   « code(x) », `8` sous « lien souligne », et **`9`** (Underline|Bold) sous le gras **dans**
   le lien.
7. `web_lecture_emphase.txt` — ni le commentaire, ni le `<style>`, ni le `<title>` n'apparaît.
   ⚠️ **`<inconnu>` est un BLOC, et son texte occupe donc sa propre rangée**, séparée de
   « Un élément » et de « est un conteneur transparent. » par un interligne : c'est la ligne
   « élément inconnu » du §10.3, et c'est ce que la règle 5 du §7.4 appelle « conteneur
   transparent » — transparent pour l'**imbrication**, jamais pour le découpage en blocs.
   Lire cette forme-là dans le golden ; si l'élément inconnu sort au fil du texte, c'est que
   `is_inline_name()` l'a avalé et que la table du §10.3 n'est pas tenue.
8. Les quatre `.txt` font **exactement vingt lignes**, la dernière comprise.

Puis les **quatre** retraits de discrimination, réellement faits, dix fois chacun :

```bash
# 1. Le retrait suspendu : remplacer la branche `else` d'open_row() (les
#    espaces a la largeur du marqueur) par un `return` nu.
#    -> web_paint_reading_mode_a_list_hangs_its_continuation_rows, rangee 1.
# 2. `if (ctx_.pre)` dans put() : forcer la branche ordinaire.
#    -> web_paint_reading_mode_pre_keeps_its_spaces_and_never_truncates, ET
#       le golden citation.
# 3. `kNoSource` sur les decorations : passer sp.begin a la place.
#    -> web_paint_source_at_returns_nothing_on_a_decoration_column, ET
#       web_paint_text_in_range_skips_the_tags (la puce entre dans la plage).
# 4. La troisieme clause de l'interligne (`!(is_list(nom) && dans_li)`).
#    -> web_paint_reading_mode_a_nested_list_indents_by_two_more, rangee 3.
for i in $(seq 10); do ./build-release/termos_tests web_paint_reading_mode; done
```

Enfin, **la page se LIT, dans le vrai moteur** — c'est le critère de fin annoncé du jalon, et il
ne se constate pas depuis un test unitaire :

```bash
# LE LANCEUR, JAMAIS ~/.local/libexec/termos : seul le lanceur pose
# TERMOS_BOOT_ID, et le binaire nu repond « aucun demon » alors que le bureau
# tourne. Relever le pid AVANT et le comparer APRES : quatre sondes ont deja
# tue la session de travail de l'utilisateur.
~/.local/bin/termos --status
cp tests/vectors/lecture/titres.html /var/tmp/lecture.html
# … ouvrir le Navigateur par un CLIC dans le menu, naviguer vers
#   file:///var/tmp/lecture.html, puis chercher « Le premier titre » dans la
#   GRILLE REJOUEE (sonde.grid_has), jamais dans le flux brut : une trame n'a
#   aucun retour a la ligne, elle positionne le curseur.
~/.local/bin/termos --status   # MEME pid qu'avant
```

---

- [ ] **Étape 5 : commiter**

```bash
git add src/web/paint/reading_mode.hpp src/web/paint/reading_mode.cpp \
        src/web/paint/display_list.hpp \
        tests/test_web_paint.cpp tests/test_web_paint_golden.cpp \
        tests/vectors/lecture/ tests/golden/web_lecture_*.txt && \
git commit -m "feat(paint): le mode lecture complet -- la page se LIT

La table du §10.3 en entier : h1-h6 avec leur filet, listes a retrait
suspendu, blockquote prefixe sur chaque rangee, pre verbatim jamais tronque,
hr, br, em/strong/code et a[href] souligne en permanence.

La regle de l'interligne tient en quatre clauses locales au bloc : une
rangee vide de FIN aurait colle le paragraphe a la liste, le <ul> venant
avant ses <li> dans l'ordre du document.

Les colonnes de decoration portent kNoSource : une puce et un prefixe de
citation ne sont pas dans le document, et les rendre selectionnables les
mettrait dans le presse-papiers.

Le repli ASCII du §10.3 n'a AUCUN producteur : le moteur n'a pas de profil
de sortie, Viewport ne porte ni utf8 ni Border. Declare sur place.

Quatre goldens en 60x20, couche de style dans un fichier separe, diff
imprime avant toute regeneration."
```

---

## Tâche 9 : `<script>` — la suspension réelle, et la rangée qui le dit

Aucun script ne s'exécute avant le J3. Le J2 **suspend quand même**, pour de vrai (décision 5
de l'utilisateur) : c'est ce qui rend l'oracle d'insertion écrivable, et c'est le seul moyen
que `push_insertion_point()` / `pop_insertion_point()` cessent d'être deux méthodes que
personne n'appelle. La déclaration à l'utilisateur ne passe **ni par un journal ni par un
compteur** — elle passe par la **page** : une rangée `attr::Dim` à la place du script.

⚠️ **Cette rangée n'est PAS l'oracle de la suspension.** Un tokeniseur qui traiterait
`<script>` comme `<style>` — contenu jeté, aucune suspension — produirait exactement la même
rangée. L'oracle est ailleurs : `reentry_refusals_for_tests()`, `has_insertion_point()` faux
en fin d'analyse, et `-Wswitch` sur `ParseStatus`.

**Fichiers :**
- Modifier : `src/web/html/tree_builder.hpp` — `PendingScript`, `Action::RunScript`, `pending_script()`
- Modifier : `src/web/html/tree_builder.cpp` — la reconnaissance de `<script>` et de `</script>`
- Modifier : `src/web/html/parser.hpp` — `suspended_`, `in_pump_`, `reentry_refusals_`
- Modifier : `src/web/html/parser.cpp` — `pump()`, `resume_after_script()`, `document_write()`
- Modifier : `src/web/engine/html_page.cpp` — la branche `AwaitingScript` de `HtmlPage::layout()`
- Modifier : `src/web/paint/reading_mode.cpp` — `<script>` **sort** de `is_skipped_name()`,
  devient un propriétaire de bloc, et `build_block()` gagne sa rangée « ⟨script ignoré⟩ »
- Test : `tests/test_web_html.cpp`, `tests/test_web_paint.cpp`, `tests/test_web_page.cpp`

⚠️ **QUATRE HELPERS DE TEST DEVIENNENT FAUX CE JOUR-LÀ, ET AUCUN COMPILATEUR NE LE DIRA.** Les
tâches 5, 6 et 8 les ont écrits contre un `ParseStatus` à **trois** valeurs, avec un
`CHECK(p.pump(none) == ParseStatus::Done)` qui était exact tant qu'aucun document ne pouvait
suspendre. Ils tournent en boucle sur la première fixture à `<script>`, et c'est le superviseur
de délai qui le dira. **Les quatre sont repris dans le même commit** :

| Fichier | Helper | Ce qu'il gagne |
|---|---|---|
| `tests/test_web_html.cpp` | `parse_to_tree()` (tâche 6) | la boucle avec sa branche `AwaitingScript` → `resume_after_script()` |
| `tests/test_web_html.cpp` | le `found()` de `web_html_tree_discovers_a_meta_charset` (tâche 6) | idem |
| `tests/test_web_paint.cpp` | `Lu::Lu()` (tâche 8) | idem |
| `tests/test_web_html_bench.cpp` | `une_passe()` (tâche 5) | ⚠️ **celui-là, `-Wswitch -Werror` le refuse** : son `switch` sur `ParseStatus` ne compile plus tant que la quatrième valeur n'a pas sa branche. C'est le seul des quatre qui soit mécanique, et c'est pourquoi les trois autres sont nommés ici |

La forme commune, à écrire dans les quatre :

```cpp
  for (;;) {
    const html::ParseStatus s = p.pump(none);
    if (s == html::ParseStatus::AwaitingScript) { p.resume_after_script(); continue; }
    CHECK(s == html::ParseStatus::Done);
    break;
  }
```

**Interfaces :**

- Consomme :
  ```cpp
  // web/html/tokenizer.hpp (tâche 5)
  enum class ContentMode : uint8_t { Data, Rcdata, Rawtext, ScriptData, Plaintext };
  enum class Yield : uint8_t { Token, NeedInput, Interrupted, Done };
  void Tokenizer::set_content_mode(ContentMode m, std::string_view appropriate_end_tag);
  [[nodiscard]] Yield Tokenizer::next(Token& out, Interrupt& in);

  // web/html/input_stream.hpp (tâche 4) -- SANS APPELANT DE PRODUCTION avant celle-ci
  void InputStream::push_insertion_point();
  void InputStream::pop_insertion_point();
  [[nodiscard]] bool InputStream::has_insertion_point() const;
  [[nodiscard]] dom::WriteOutcome InputStream::write_at_insertion_point(std::string_view utf8);

  // web/html/tree_builder.hpp (tâche 6)
  [[nodiscard]] TreeBuilder::Action TreeBuilder::accept(const Token& t);
  [[nodiscard]] ContentMode TreeBuilder::requested_mode() const;
  [[nodiscard]] std::string_view TreeBuilder::requested_end_tag() const;
  // ⚠️ PRODUITE PAR LA TÂCHE 6, ET C'EST ICI QU'ELLE GAGNE SON UNIQUE APPELANT
  // DE PRODUCTION. La tâche 2 la renvoyait à la tâche 3, la tâche 3 l'a refusée
  // (son restart_with() construit un analyseur neuf, pile vide) : sans le
  // producteur nommé de la tâche 6, resume_after_script() ci-dessous NE
  // COMPILAIT PAS. §7.4, §8.4, §15.1 n° 8.
  void TreeBuilder::revalidate_open_elements();
  // ⚠️ ET LE PARAGRAPHE « ORPHELINE DÉCLARÉE » POSÉ SUR ELLE À LA TÂCHE 6 DOIT
  // ÊTRE RETIRÉ AUJOURD'HUI, en même temps que ce commentaire-ci : c'est
  // l'exigence que chaque orpheline déclarée porte sur place. Seule sa BRANCHE
  // discriminante -- dépiler un nœud mort -- reste éteinte, et elle se
  // redéclare telle dans le rapport de cette tâche.

  // web/dom/mutation.hpp (tâche 2)
  [[nodiscard]] dom::NodeId Mutation::create_element(std::string_view local_name, SourceSpan span);
  [[nodiscard]] bool Mutation::insert_before(NodeId parent, NodeId child, NodeId before);
  [[nodiscard]] bool Mutation::append_data(NodeId text_node, std::string_view data, SourceSpan span);

  // web/engine/halt.hpp (tâche 1) · web/paint (tâche 8)
  enum class Halt : uint8_t { Done, Stopped };
  struct paint::Segment { std::string text; sshos::Style style;
                          std::vector<size_t> col_source; dom::NodeId node; };
  ```

- Produit — les **corps** ; si la tâche 2 a déjà posé les déclarations, ce qui suit les remplit :
  ```cpp
  // web/html/tree_builder.hpp
  struct PendingScript {
    dom::NodeId element;   // le <script> DÉJÀ inséré dans l'arbre
    std::string text;      // son contenu textuel
    std::string src;       // l'attribut src ; TOUJOURS VIDE au J2
    size_t offset = 0;
  };
  [[nodiscard]] const PendingScript& TreeBuilder::pending_script() const;

  // web/html/parser.hpp
  enum class ParseStatus : uint8_t { Done, NeedInput, AwaitingScript, Interrupted };
  [[nodiscard]] ParseStatus HtmlParser::pump(Interrupt& in);
  [[nodiscard]] const PendingScript& HtmlParser::pending_script() const;
  void HtmlParser::resume_after_script();
  [[nodiscard]] dom::WriteOutcome HtmlParser::document_write(std::string_view utf8);
  [[nodiscard]] bool HtmlParser::suspended() const;
  [[nodiscard]] bool HtmlParser::has_insertion_point() const;
  [[nodiscard]] size_t HtmlParser::reentry_refusals_for_tests() const;
  ```

- [ ] **Étape 1 : écrire le test qui échoue**

Les cas d'analyse vont dans `tests/test_web_html.cpp` (préfixe `web_html_`), celui de la page
dans `tests/test_web_page.cpp` (préfixe `web_page_html_`), celui du mode lecture dans
`tests/test_web_paint.cpp` (préfixe `web_paint_`). **Tout à plat dans `tests/`** : le glob de
`CMakeLists.txt:26` n'est **pas** récursif, un `tests/web/…` serait ignoré en silence.

```cpp
// tests/test_web_html.cpp -- ajouts

// Sérialisation canonique, LOCALE AU FICHIER DE TEST : elle ne sert qu'à
// comparer deux arbres, et elle n'emprunte rien à ce qu'elle vérifie.
namespace {
std::string serialize_tree(const dom::Document& d, dom::NodeId n) {
  if (!d.alive(n)) return "";
  std::string out;
  const auto k = d.kind(n);
  if (k == dom::NodeKind::Element) {
    out += "<" + std::string(d.local_name(n).value_or("?")) + ">";
  } else if (k == dom::NodeKind::Text) {
    out += "\"" + std::string(d.data(n).value_or("")) + "\"";
  } else if (k == dom::NodeKind::Comment) {
    out += "<!--" + std::string(d.data(n).value_or("")) + "-->";
  } else if (k == dom::NodeKind::Document) {
    out += "#doc";
  } else {
    out += "#dt";
  }
  out += "(";
  for (auto c = d.first_child(n); c; c = d.next_sibling(*c)) out += serialize_tree(d, *c);
  return out + ")";
}

// Alimente TOUT le document d'un coup, puis clôt : la queue après le
// <script> est donc DÉJÀ en tampon et NON CONSOMMÉE quand la suspension
// arrive -- c'est la seule forme où le point d'insertion a un ailleurs où
// se tromper (oracle O2).
void feed_whole(html::HtmlParser& p, std::string_view doc) {
  p.append(doc);
  p.close();
}
}  // namespace

TEST(web_html_parser_suspends_on_a_script_and_names_what_it_carries) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<p>a<script src=\"\">W</script>b</p>");

  Interrupt in;
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK(p.suspended());
  CHECK_EQ(p.pending_script().text, std::string("W"));
  // `element` EST POSÉ, et c'est l'entrée n° 12 de l'inventaire du §15.1 :
  // seul l'instant où le script est rencontré sait OÙ il était.
  REQUIRE(p.pending_script().element.valid());
  CHECK(doc.alive(p.pending_script().element));
  CHECK_EQ(std::string(doc.local_name(p.pending_script().element).value_or("?")),
           std::string("script"));
  // `src` est PORTÉ, jamais suivi (§14.2, J5a). Vide ici parce que
  // l'attribut est vide, pas parce qu'on l'ignore -- le cas suivant le
  // distingue.
  CHECK_EQ(p.pending_script().src, std::string(""));
  // LE POINT D'INSERTION EST OUVERT PENDANT LA SUSPENSION, et c'est lui
  // qui donne à push_insertion_point() son premier appelant de production.
  CHECK(p.has_insertion_point());
}

TEST(web_html_parser_carries_the_src_of_a_script_it_will_never_fetch) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<script src=\"a.js\"></script>");
  Interrupt in;
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  // SANS CE CHAMP, un <script src> serait indistinguable d'un <script>
  // vide : un silence là où la doctrine du module exige un refus nommé.
  CHECK_EQ(p.pending_script().src, std::string("a.js"));
  CHECK_EQ(p.pending_script().text, std::string(""));
}

TEST(web_html_parser_refuses_to_pump_while_suspended) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<p>a<script>W</script>b</p>");

  Interrupt in;
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK_EQ(p.reentry_refusals_for_tests(), size_t(0));

  // TROIS POMPES DE TROP, ET AUCUNE NE CONSOMME UN OCTET : un
  // resume_after_script() oublié devient VISIBLE au lieu d'être un gel
  // silencieux.
  for (int i = 0; i < 3; ++i) CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK_EQ(p.reentry_refusals_for_tests(), size_t(3));

  p.resume_after_script();
  while (p.pump(in) != html::ParseStatus::Done) { /* jusqu'au bout */ }

  // ET LA PREUVE QU'AUCUN OCTET N'A ÉTÉ MANGÉ : l'arbre est celui d'une
  // analyse sans les trois pompes de trop. Compter les refus ne suffirait
  // pas -- un compteur peut monter pendant qu'on consomme.
  dom::Document temoin;
  dom::Mutation mut2(temoin);
  html::HtmlParser q(mut2, temoin.root());
  feed_whole(q, "<p>a<script>W</script>b</p>");
  Interrupt in2;
  CHECK(q.pump(in2) == html::ParseStatus::AwaitingScript);
  q.resume_after_script();
  while (q.pump(in2) != html::ParseStatus::Done) { /* jusqu'au bout */ }

  CHECK_EQ(serialize_tree(doc, doc.root()), serialize_tree(temoin, temoin.root()));
}

TEST(web_html_parser_leaves_no_insertion_point_behind) {
  // LA PROPRIÉTÉ OBSERVABLE SANS INTERPRÈTE (§7.5) : après une analyse
  // complète d'une page à DEUX <script>, has_insertion_point() est FAUX.
  // Un pop oublié fuirait ici, et le document.write du script suivant
  // atterrirait au mauvais endroit -- au J3, en silence.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<p>un<script>A</script>deux<script>B</script>trois</p>");

  Interrupt in;
  int suspensions = 0;
  for (;;) {
    const html::ParseStatus s = p.pump(in);
    if (s == html::ParseStatus::Done) break;
    if (s == html::ParseStatus::AwaitingScript) { ++suspensions; p.resume_after_script(); }
  }
  CHECK_EQ(suspensions, 2);
  CHECK(!p.suspended());
  CHECK(!p.has_insertion_point());
}

TEST(web_html_parser_a_resume_without_a_suspension_changes_nothing) {
  // DISCRIMINE LA GARDE `if (!suspended_) return;` DE resume_after_script().
  // Sans elle, ce second appel dépile un point d'insertion qui n'est pas le
  // sien -- sur une PILE, c'est celui du script ENGLOBANT qui disparaît.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<script>A</script>");
  Interrupt in;
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  p.resume_after_script();
  p.resume_after_script();   // celui de trop
  p.resume_after_script();   // et encore un
  CHECK(!p.has_insertion_point());
  while (p.pump(in) != html::ParseStatus::Done) { /* jusqu'au bout */ }
  CHECK(!p.has_insertion_point());
}

TEST(web_html_parser_refuses_a_write_from_inside_its_own_pump) {
  // LA THÈSE DU §4.5, RENDUE MÉCANIQUE : pump() n'est JAMAIS réentrée, donc
  // une écriture qui viendrait de l'intérieur n'a pas de point d'insertion
  // à elle. Le seul appelant possible au J2 est un cas ; au J3 ce sera un
  // script, qui s'exécute APRÈS le retour de pump(), jamais dedans.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<p>a</p>");
  // HORS analyse et HORS suspension : aucun point d'insertion ouvert.
  CHECK(p.document_write("<b>x</b>") == dom::WriteOutcome::NoInsertionPoint);

  // PENDANT une suspension : accepté, et c'est la porte du J3.
  dom::Document d2;
  dom::Mutation m2(d2);
  html::HtmlParser q(m2, d2.root());
  feed_whole(q, "<p>a<script>W</script>b</p>");
  Interrupt in;
  CHECK(q.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK(q.document_write("<b>x</b>") == dom::WriteOutcome::Written);
}

TEST(web_html_a_script_end_tag_split_across_two_slices_still_closes_it) {
  // LE DÉFAUT CLASSIQUE D'UN TOKENISEUR REPRENABLE : `</scr` + `ipt>` à
  // cheval sur deux append(). peek() rend -1 à la frontière, et -1 ne veut
  // PAS dire « fin du document » tant que closed() est faux.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  Interrupt in;
  p.append("<p>a<script>W</scr");
  CHECK(p.pump(in) == html::ParseStatus::NeedInput);
  p.append("ipt>b</p>");
  p.close();
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK_EQ(p.pending_script().text, std::string("W"));
  p.resume_after_script();
  while (p.pump(in) != html::ParseStatus::Done) { /* jusqu'au bout */ }
  // « b » est bien SORTI du script : il est du texte, pas du corps de W.
  CHECK(serialize_tree(doc, doc.root()).find("\"b\"") != std::string::npos);
}
```

```cpp
// tests/test_web_paint.cpp -- ajouts
//
// ⚠️ NI `row_text()` NI UN SECOND PILOTE D'ANALYSE NE SONT REDÉFINIS ICI : la
// tâche 8 a déjà posé `row_text(const paint::DisplayList&, uint32_t)` et la
// classe `Lu` dans l'espace anonyme de CE fichier. Les redéfinir serait une
// redéfinition dans la même unité de traduction -- une erreur de compilation --
// et deux `row_text` aux règles d'espaces différentes (celui de la tâche 8
// élague les espaces de fin) rendraient les assertions incomparables entre
// cas voisins. `Lu` reçoit sa branche `AwaitingScript` dans ce même commit
// (voir la table des quatre helpers, plus haut).

TEST(web_paint_reading_mode_says_a_script_was_ignored_instead_of_hiding_it) {
  Lu l("<body><p>avant</p><script>var x = 1;</script><p>apres</p></body>", 60);

  bool vue = false;
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    if (row_text(l.list(), y).find("script ignor") == std::string::npos) continue;
    vue = true;
    CHECK_EQ(row_text(l.list(), y),
             std::string("⟨script ignoré : aucun moteur JavaScript avant le jalon 3⟩"));
    REQUIRE(!l.list().row(y).segments.empty());
    // attr::Dim, ET LE NŒUD DU <script> : la rangée est cliquable comme
    // n'importe quelle autre, et le hit-test y répond l'élément réel.
    CHECK_EQ(l.list().row(y).segments.front().style.attrs, uint16_t(sshos::attr::Dim));
    CHECK(l.list().row(y).segments.front().node.valid());
    CHECK_EQ(std::string(l.doc().local_name(l.list().row(y).segments.front().node)
                             .value_or("?")),
             std::string("script"));
    // ⚠️ ET LA RANGÉE N'EST PAS SÉLECTIONNABLE : ce texte n'est pas dans le
    // document. Sans kNoSource, source_at() rendrait le décalage du `<` de la
    // balise et la sélection du J4 copierait « ⟨script ignoré… » à la place
    // des octets que l'utilisateur a désignés.
    CHECK(l.list().source_at(0, y) == std::nullopt);
  }
  CHECK(vue);
}

TEST(web_paint_reading_mode_never_paints_the_body_of_a_script) {
  Lu l("<body><script>alert('ATTAQUE')</script></body>", 60);
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    CHECK(row_text(l.list(), y).find("ATTAQUE") == std::string::npos);
    CHECK(row_text(l.list(), y).find("alert") == std::string::npos);
  }
}

TEST(web_paint_reading_mode_folds_the_ignored_script_row_instead_of_losing_it) {
  // LE MODE LECTURE NE PERD JAMAIS DE CONTENU (§10.3) : à 20 colonnes la
  // déclaration tient sur plusieurs rangées, et leur concaténation la rend
  // EN ENTIER. Une troncature à `cols` passerait le cas précédent (60
  // colonnes suffisent) et échouerait ici.
  Lu l("<body><script>x</script></body>", 20);
  std::string tout;
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    const std::string r = row_text(l.list(), y);
    if (r.empty()) continue;
    if (!tout.empty()) tout += " ";
    tout += r;
  }
  CHECK(tout.find("aucun moteur JavaScript avant le jalon 3⟩") != std::string::npos);
}

TEST(web_paint_reading_mode_ignores_a_script_that_lives_in_the_head) {
  // rebuild() PART DE doc.body() : un <script> du head n'est jamais
  // visité, donc jamais déclaré. Dit par un cas plutôt que déduit du
  // point de départ, qui peut changer.
  Lu l("<head><script>x</script></head><body><p>texte</p></body>", 60);
  for (uint32_t y = 0; y < l.list().height(); ++y) {
    CHECK(row_text(l.list(), y).find("script ignor") == std::string::npos);
  }
}
```

```cpp
// tests/test_web_page.cpp -- ajouts

TEST(web_page_html_a_page_with_two_scripts_finishes_its_layout) {
  // ⚠️ CE CAS DISCRIMINE PAR DÉPASSEMENT DE DÉLAI, PAS PAR ASSERTION.
  // Sans le `parser_.resume_after_script()` de la branche AwaitingScript,
  // pump() rend AwaitingScript sans consommer un octet, la boucle
  // `while (!parse_done_)` tourne pour toujours, et c'est le SUPERVISEUR
  // de tests/main.cpp qui rapporte l'échec (fail_timeout, 30 000 ms par
  // défaut, réglable par TERMOS_TEST_TIMEOUT_MS). Vérifier la
  // discrimination avec TERMOS_TEST_TIMEOUT_MS=5000 pour ne pas attendre
  // trente secondes vingt fois.
  const std::string src =
      "<html><head><title>T</title></head><body>"
      "<p>un</p><script>A</script><p>deux</p><script>B</script><p>trois</p>"
      "</body></html>";
  Url base;
  base.scheme = "file";
  base.has_host = true;
  base.path = "/var/tmp/p.html";

  HtmlPage page(src, "", base);
  Interrupt in;
  CHECK(page.layout(60, in) == Halt::Done);
  CHECK(page.height() > 0);

  Grid g;
  g.cols = 60;
  g.rows = 20;
  page.paint(g, 0, 20);
  bool vue = false;
  for (uint16_t y = 0; y < 20; ++y) {
    if (row_text(g, y).find("script ignor") != std::string::npos) vue = true;
  }
  CHECK(vue);
}

TEST(web_page_html_a_stop_during_a_script_page_leaves_it_resumable) {
  // Halt::Stopped puis une seconde mise en page qui va au bout : la
  // suspension de script et l'interruption de courtoisie sont DEUX choses,
  // et les confondre laisserait un point d'insertion ouvert derrière.
  const std::string src = "<body><p>a</p><script>W</script><p>b</p></body>";
  Url base;
  base.scheme = "file";
  base.has_host = true;
  base.path = "/var/tmp/p.html";

  HtmlPage page(src, "", base);
  int appels = 0;
  Interrupt tot([&appels] { return ++appels >= 1; });
  const Halt h1 = page.layout(60, tot);
  Interrupt libre;
  const Halt h2 = page.layout(60, libre);
  CHECK(h1 == Halt::Stopped || h1 == Halt::Done);   // selon où le poll tombe
  CHECK(h2 == Halt::Done);
  CHECK(page.height() > 0);
}
```

- [ ] **Étape 2 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_`

Attendu : **ÉCHEC de compilation d'abord** —
« `error: 'pending_script' is not a member of 'sshos::web::html::HtmlParser'` » et
« `error: 'reentry_refusals_for_tests' was not declared in this scope` ». Une fois les
déclarations posées et les corps laissés vides, l'échec devient
« `FAIL tests/test_web_html.cpp:… CHECK(p.pump(in) == html::ParseStatus::AwaitingScript)` »
(rien ne produit `AwaitingScript`), puis
« `FAIL tests/test_web_paint.cpp:… CHECK(vue)` » (aucune rangée ne dit rien), puis
« `FAIL web_page_html_a_page_with_two_scripts_finishes_its_layout  timeout : le cas n'a pas
rendu la main en 30000 ms` » si la branche `AwaitingScript` de `HtmlPage` oublie de reprendre.

- [ ] **Étape 3 : l'implémentation minimale**

```cpp
// src/web/html/tree_builder.cpp -- dans accept(), branche StartTagToken.

// <script> : INSÉRÉ D'ABORD, TOKENISÉ EN ScriptData ENSUITE. L'ordre
// compte -- `pending_.element` doit désigner un nœud DÉJÀ dans l'arbre,
// sans quoi le J3 aurait un currentScript détaché.
if (t.name == "script") {
  // ⚠️ ON PASSE PAR `current()` ET PAR `switch_to()`, PAS PAR `open_.back()` NI
  // PAR DEUX MEMBRES ÉCRITS À LA MAIN : depuis la tâche 6, `open_` porte des
  // `OpenElement{id, name}` et non des `NodeId` -- `open_.back()` ne se
  // convertit pas en poignée -- et les deux membres du mode s'appellent
  // `requested_` et `requested_end_tag_`, que `switch_to()` pose ensemble.
  // Sur une pile vide, `current()` rend la racine du document plutôt que de
  // déréférencer un `back()` inexistant.
  if (!body_open_) ensure_body({t.offset, t.end});
  const dom::NodeId e = mut_.create_element("script", dom::SourceSpan{t.offset, t.end});
  if (!mut_.insert_before(current(), e, dom::kNullNode)) return Action::Continue;
  open_.push_back({e, "script"});
  script_element_ = e;
  script_text_.clear();
  script_offset_ = t.offset;
  script_src_.clear();
  for (const Attribute& a : t.attrs) {
    if (a.name == "src") script_src_ = a.value;
    (void)mut_.set_attr(e, a.name, a.value);
  }
  return switch_to(ContentMode::ScriptData, "script");
}

// … dans la branche CharacterToken, AVANT le collage au dernier nœud Text :
// LE CONTENU D'UN <script> NE DEVIENT PAS UN NŒUD TEXT PEINT ; il est
// accumulé pour PendingScript, et l'élément reste vide dans l'arbre. C'est
// ce qui fait que le mode lecture n'a rien à filtrer -- il n'y a rien à
// filtrer.
if (script_element_.valid() && !open_.empty() && open_.back().id == script_element_) {
  // `encode_utf8()` (common/utf8.hpp), le MÊME que celui d'append_char() --
  // il n'existe pas d'`utf8_of()` dans ce dépôt.
  script_text_ += encode_utf8(t.ch);
  return Action::Continue;
}

// … dans la branche EndTagToken :
if (t.name == "script" && script_element_.valid()) {
  // LE TOKENISEUR EST DÉJÀ REVENU EN Data DE LUI-MÊME : la norme fait
  // « switch to the data state » en émettant la balise fermante
  // appropriée (ScriptDataEndTagName sur `>`), donc RIEN à redemander ici.
  // Le redemander poserait un second SwitchTokenizer que pump() honorerait
  // APRÈS la suspension, à un moment où le mode n'a plus de sens.
  while (!open_.empty() && open_.back().id != script_element_) open_.pop_back();
  if (!open_.empty()) open_.pop_back();
  pending_ = PendingScript{script_element_, script_text_, script_src_, script_offset_};
  script_element_ = dom::kNullNode;
  return Action::RunScript;
}
```

```cpp
// src/web/html/parser.cpp

ParseStatus HtmlParser::pump(Interrupt& in) {
  // ⚠️ SANS CONSOMMER UN OCTET, et le compteur monte : un
  // resume_after_script() oublié devient VISIBLE au lieu d'être un gel
  // silencieux (§13).
  if (suspended_) {
    ++reentry_refusals_;
    return ParseStatus::AwaitingScript;
  }
  // RAII, PAS UN `in_pump_ = false` EN FIN DE FONCTION : il y a quatre
  // `return` dans la boucle, et un cinquième s'ajoutera au J3.
  struct Marque {
    bool& f;
    explicit Marque(bool& x) : f(x) { f = true; }
    ~Marque() { f = false; }
  } marque(in_pump_);

  for (;;) {
    Token t;
    switch (tok_.next(t, in)) {
      case Yield::Interrupted: return ParseStatus::Interrupted;
      case Yield::NeedInput:   return ParseStatus::NeedInput;
      case Yield::Done:        return ParseStatus::Done;
      case Yield::Token:       break;
    }
    switch (tb_.accept(t)) {
      case TreeBuilder::Action::Continue:
        break;
      case TreeBuilder::Action::SwitchTokenizer:
        tok_.set_content_mode(tb_.requested_mode(), tb_.requested_end_tag());
        break;
      case TreeBuilder::Action::RunScript:
        // LE POINT DE SUSPENSION, ET IL SE FAIT EN RENDANT LA MAIN : le
        // point d'insertion s'ouvre ICI, sur la PILE, et c'est ce que le
        // document.write du script trouvera au J3.
        suspended_ = true;
        in_.push_insertion_point();
        return ParseStatus::AwaitingScript;
      case TreeBuilder::Action::Stop:
        return ParseStatus::Done;
    }
  }
}

void HtmlParser::resume_after_script() {
  // ⚠️ LA GARDE N'EST PAS DE LA DÉFENSE : le point d'insertion est une
  // PILE. Un resume de trop dépilerait celui du script ENGLOBANT, et le
  // write suivant atterrirait au mauvais endroit -- en silence.
  // Cas : web_html_parser_a_resume_without_a_suspension_changes_nothing
  if (!suspended_) return;
  suspended_ = false;
  in_.pop_insertion_point();
  // LA PILE D'ÉLÉMENTS OUVERTS PEUT AVOIR DES POIGNÉES MORTES depuis le
  // J3 (un script qui retire un élément ouvert). Appelée dès le J2 pour
  // que le chemin existe ; sa branche discriminante, elle, est éteinte et
  // déclarée telle (§15.1, n° 8).
  tb_.revalidate_open_elements();
}

dom::WriteOutcome HtmlParser::document_write(std::string_view utf8) {
  // ⚠️ REFUSÉ DEPUIS L'INTÉRIEUR DE pump(). La thèse du §4.5 est que
  // pump() n'est JAMAIS réentrée : une écriture qui viendrait de
  // l'intérieur voudrait dire qu'un script tourne dans la boucle
  // d'analyse, ce que ce modèle ne permet pas. NoInsertionPoint est la
  // bonne issue -- au J3 elle déclenchera le document.open() implicite.
  if (in_pump_) return dom::WriteOutcome::NoInsertionPoint;
  return in_.write_at_insertion_point(utf8);
}

bool HtmlParser::suspended() const { return suspended_; }
bool HtmlParser::has_insertion_point() const { return in_.has_insertion_point(); }
size_t HtmlParser::reentry_refusals_for_tests() const { return reentry_refusals_; }
const PendingScript& HtmlParser::pending_script() const { return tb_.pending_script(); }
```

```cpp
// src/web/engine/html_page.cpp -- dans HtmlPage::layout(), la branche du §7.6

      case ParseStatus::AwaitingScript:
        // LA SPÉCIFICATION OBSERVABLE DU J2, ET CE N'EST PAS UN BOUCHON :
        // « les scripts ne font rien ». Le chemin est traversé POUR DE
        // VRAI dès qu'une page contient un <script> ; seul le CORPS attend
        // le J3, où ce bloc devient bind::run_script(host_,
        // parser_.pending_script()).
        //
        // ⚠️ AUCUN JOURNAL ICI, ET AUCUN COMPTEUR NON PLUS. web/engine
        // gagnerait une arête vers daemon/ que couches.py n'exempte que
        // pour web/renderer, et un `scripts_ignored_` serait un champ SANS
        // LECTEUR dans le fichier même qui existe pour fermer ce défaut.
        // La déclaration à l'utilisateur passe par la PAGE.
        //
        // ⚠️ ET CET APPEL EST SUR LE CHEMIN DE SORTIE UNIQUE DU SCRIPT AU
        // J2. Le retirer ne casse aucune assertion : il fait tourner cette
        // boucle POUR TOUJOURS (pump() rend AwaitingScript sans consommer).
        // Cas : web_page_html_a_page_with_two_scripts_finishes_its_layout,
        // qui discrimine par dépassement de délai.
        parser_.resume_after_script();
        break;
```

**Trois retouches à `src/web/paint/reading_mode.cpp`, et il faut les trois — chacune seule
laisse la rangée INATTEIGNABLE.**

**(1) `<script>` sort de l'inventaire des écartés.** Le commentaire que la tâche 8 y a posé
disparaît avec lui : *« ⚠️ `<script>` EST ICI AU J2 ET IL EN SORT À LA TÂCHE 9, où il gagne sa
rangée « ⟨script ignoré⟩ ». **CE COMMENTAIRE DOIT ÊTRE RETIRÉ CE JOUR-LÀ.** »*

```cpp
[[nodiscard]] bool is_skipped_name(std::string_view n) {
  return n == "head" || n == "style" || n == "title" ||
         n == "textarea" || n == "noscript";
}
```

**(2) Il devient donc un propriétaire de bloc, mécaniquement.** `is_block_name()` est la liste
**négative** posée à la tâche 8 — `!is_inline_name(n) && !is_skipped_name(n)` — donc retirer
`"script"` des écartés suffit : `block_owners()` cesse de sauter son sous-arbre, et
`walk_inline()` cesse de le traverser (il l'écarte désormais par `is_block_name(nom)`, comme
tout autre bloc). **Aucune ligne à écrire pour ce point-là**, et c'est ce qui rend la rangée
atteignable au lieu de la laisser dans une branche morte.

⚠️ **Et un `<script>` du `<head>` reste invisible** : `block_owners()` part de `doc.body()` et
`head` est toujours dans les écartés, donc il n'est jamais visité.
Cas : `web_paint_reading_mode_ignores_a_script_that_lives_in_the_head`.

**(3) `build_block()` gagne sa branche**, à côté de celle de `<hr>` et **avant** la descente en
ligne :

```cpp
Halt ReadingModeBuilder::build_block(const dom::Document& doc, dom::NodeId owner,
                                     uint16_t cols, bool premier, Interrupt& in,
                                     Block& out) const {
  const BlockContext ctx = context_of(doc, owner, premier);
  const std::string_view nom = *doc.local_name(owner);

  RowEmitter em(cols, ctx, out);
  if (ctx.fill_rule) {                       // <hr>
    em.fill(U'─');
  } else if (nom == "script") {
    // LA DÉCLARATION À L'UTILISATEUR (§10.3). Elle ne descend PAS dans les
    // enfants : au J2 le <script> n'en a aucun -- son contenu est parti dans
    // PendingScript (tâche 9, TreeBuilder) -- et ne pas descendre est ce qui
    // garantit qu'un jour où il en aurait, le corps ne serait toujours pas
    // peint. Cas : web_paint_reading_mode_never_paints_the_body_of_a_script.
    //
    // ⚠️ ELLE PASSE PAR `RowEmitter`, COMME TOUT LE RESTE. Il n'existe pas
    // d'`emit_wrapped()` : l'API d'émission de la tâche 8 est
    // `RowEmitter em(cols, ctx, out)` puis `em.put(...)`, et c'est elle qui
    // porte le repli sur les frontières de mots. MÊME REPLI QU'UN
    // PARAGRAPHE, donc -- le mode lecture ne perd jamais de contenu, même à
    // 20 colonnes.
    // Cas : web_paint_reading_mode_folds_the_ignored_script_row_instead_of_losing_it
    //
    // ⚠️ `kNoSource` SUR CHAQUE COLONNE, ET C'EST LA RÈGLE DE LA TÂCHE 8, PAS
    // UNE EXCEPTION : ce texte N'EST PAS DANS LE DOCUMENT, exactement comme
    // une puce ou un préfixe de citation. Lui donner le décalage du `<script>`
    // ferait rendre à text_in_range() une déclaration que l'utilisateur n'a
    // jamais tapée, à la place des octets qu'il a sélectionnés, et
    // source_at() désignerait un `<` de balise. Avec kNoSource, la rangée est
    // affichée, cliquable, et INSÉLECTIONNABLE.
    // Cas : web_paint_source_at_returns_nothing_on_a_decoration_column
    //
    // ⚠️ LE NŒUD, LUI, EST BIEN CELUI DU `<script>` : le hit-test répond
    // l'élément réel, et la rangée se comporte comme n'importe quelle autre.
    //
    // ⚠️ PAS DE REPLI ASCII, ET C'EST LA LIMITATION HÉRITÉE DÉCLARÉE À LA
    // TÂCHE 8, PAS UN OUBLI : rebuild() ne reçoit AUCUN profil de sortie,
    // parce qu'aucune App n'en reçoit. Le jour où le profil descend jusqu'ici,
    // `⟨ ⟩` deviennent `< >` -- et ce paragraphe disparaît avec les deux
    // autres qui le disent.
    static constexpr std::string_view kIgnore =
        "⟨script ignoré : aucun moteur JavaScript avant le jalon 3⟩";
    sshos::Style st;
    st.attrs = sshos::attr::Dim;
    for (size_t p = 0; p < kIgnore.size();) {
      char32_t cp = 0;
      p += utf8_decode(kIgnore, p, cp);
      em.put(cp, kNoSource, st, owner);
    }
    em.finish();
  } else {
    sshos::Style st;
    st.attrs = ctx.attrs;
    if (walk_inline(doc, owner, st, em, in) == Halt::Stopped) return Halt::Stopped;
    em.finish();
    if (ctx.rule_under && em.rows_produites() > 0) em.fill(U'─');
  }

  /* … la quatrième clause de l'interligne, inchangée depuis la tâche 8 … */
  return Halt::Done;
}
```

⚠️ **Ce que l'implémenteur doit vérifier en RETIRANT, une garde à la fois** (10 à 20
exécutions chacune, jamais une) :

| Retrait | Le cas qui tombe |
|---|---|
| `if (suspended_) { ++reentry_refusals_; … }` | `web_html_parser_refuses_to_pump_while_suspended` |
| `if (!suspended_) return;` de `resume_after_script()` | `web_html_parser_a_resume_without_a_suspension_changes_nothing` |
| `if (in_pump_)` de `document_write()` | `web_html_parser_refuses_a_write_from_inside_its_own_pump` — ⚠️ **et c'est ici, pas à la tâche 4, que cette garde cesse d'être non discriminée** : jusqu'à aujourd'hui aucune branche ne pouvait rentrer dans `pump()`, et la tâche 4 l'avait déclaré tel quel |
| `parser_.resume_after_script()` de `HtmlPage::layout()` | `web_page_html_a_page_with_two_scripts_finishes_its_layout`, **par dépassement de délai** — `TERMOS_TEST_TIMEOUT_MS=5000` pour ne pas attendre trente secondes vingt fois |
| `tb_.revalidate_open_elements()` de `resume_after_script()` | **AUCUN, et c'est déclaré** : sa branche discriminante — dépiler un nœud MORT — n'a aucun producteur au J2, seul un script pouvant retirer un élément que la pile tient encore. Elle est couverte par le cas direct de la tâche 6 (`web_html_tree_revalidate_pops_the_dead_handles_only`), jamais par un chemin de production. §15.1 n° 8 |
| `"script"` retiré de `is_skipped_name()` **remis en place** | `web_paint_reading_mode_says_a_script_was_ignored_instead_of_hiding_it` : `block_owners()` réécarte le sous-arbre, la branche de `build_block()` redevient morte, `CHECK(vue)` tombe. **C'est le retrait qui prouve que la rangée est atteignable**, et pas seulement écrite |
| `em.put(cp, kNoSource, …)` → `em.put(cp, doc.span(owner)->begin, …)` | la dernière assertion du même cas (`source_at(0, y) == std::nullopt`) |

**Toute garde qu'aucun de ces cas ne discrimine se déclare telle dans le rapport de tâche**,
jamais couverte par un cas complaisant.

- [ ] **Étape 4 : le relancer et constater le succès**

```bash
cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_html_ \
  && ./build-release/termos_tests web_paint_ && ./build-release/termos_tests web_page_
cmake --build build-debug -j"$(nproc)" && ./build-debug/termos_tests web_    # ASan/UBSan
```

Puis la discrimination, **en retirant réellement** :

```bash
TERMOS_TEST_TIMEOUT_MS=5000 ./build-release/termos_tests web_page_html_
```

- [ ] **Étape 5 : commiter**

```bash
git add src/web/html src/web/engine src/web/paint tests/test_web_html.cpp \
        tests/test_web_paint.cpp tests/test_web_page.cpp
git commit -m "feat(navigateur): le script suspend pour de vrai, et la page le dit"
```

---

## Tâche 10 : le protocole d'objet hôte, et les quatre coutures qui composent

C'est **l'orpheline assumée du jalon**, nommée en toutes lettres au §13 du maître, et la
raison même pour laquelle *JS passe avant CSS*. La différer, c'est concevoir la surface
publique du `Document` contre les seuls besoins du constructeur d'arbre — qui n'a besoin
d'**aucun** des trois verbes — et laisser le J3 la redessiner de zéro, en redessinant
`Document` avec.

⚠️ **Aucun garde du compilateur ne couvre ces cinq méthodes : ce sont des VIRTUELLES**, et
`tools/atteignabilite.py` ne les verra pas non plus (la vtable de `DomHost` les référence même
si personne ne les appelle). **Leur filet est O5, et rien d'autre.** C'est pourquoi cette tâche
livre l'oracle avant la classe.

⚠️ **Ce que `test_web_reentrance.cpp` NE prouve PAS, et il faut l'écrire là où il vit** : il
prouve que les quatre coutures **composent**. Il ne prouve à aucun moment qu'un **appelant de
production** existe, et rien au J2 ne le prouvera — défaut n° 10 du §9 bis de `REPRISE.md`,
assumé.

**Fichiers :**
- Créer : `src/web/dom/host.hpp`
- Créer : `src/web/dom/host.cpp`
- Test : `tests/test_web_host.cpp`
- Test : `tests/test_web_reentrance.cpp`

**Interfaces :**

- Consomme :
  ```cpp
  // web/dom/document.hpp (tâches 2, 3, 7)
  [[nodiscard]] NodeId Document::root() const;
  [[nodiscard]] bool Document::alive(NodeId n) const;
  [[nodiscard]] std::optional<NodeKind> Document::kind(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> Document::parent(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> Document::first_child(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> Document::next_sibling(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> Document::local_name(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> Document::data(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> Document::attr(NodeId n, std::string_view name) const;
  [[nodiscard]] std::optional<SourceSpan> Document::span(NodeId n) const;
  [[nodiscard]] uint64_t Document::subtree_modified(NodeId n) const;

  // web/dom/mutation.hpp (tâches 2, 3)
  explicit Mutation::Mutation(Document& doc);
  [[nodiscard]] NodeId Mutation::create_element(std::string_view local_name, SourceSpan span);
  [[nodiscard]] NodeId Mutation::create_text(std::string_view data, SourceSpan span);
  [[nodiscard]] bool Mutation::insert_before(NodeId parent, NodeId child, NodeId before);
  [[nodiscard]] bool Mutation::remove(NodeId child);
  [[nodiscard]] bool Mutation::set_attr(NodeId elem, std::string_view name, std::string_view value);
  [[nodiscard]] bool Mutation::set_data(NodeId node, std::string_view data, SourceSpan span);
  [[nodiscard]] bool Mutation::destroy(NodeId node);
  void Mutation::clear_children(NodeId parent);

  // web/dom/write_outcome.hpp (tâche 4) · web/html/parser.hpp (tâche 9)
  enum class WriteOutcome : uint8_t { Written, NoInsertionPoint, Quota };
  [[nodiscard]] dom::WriteOutcome HtmlParser::document_write(std::string_view utf8);
  void HtmlParser::resume_after_script();
  [[nodiscard]] const PendingScript& HtmlParser::pending_script() const;

  // web/paint (tâche 8)
  [[nodiscard]] Halt ReadingModeBuilder::rebuild(const dom::Document&, uint16_t,
                                                 Interrupt&, DisplayList&);
  [[nodiscard]] std::string DisplayList::text_in_range(size_t a, size_t b) const;
  [[nodiscard]] uint32_t DisplayList::blocks_rebuilt_for_tests() const;
  ```

- Produit :
  ```cpp
  // src/web/dom/host.hpp
  struct HostUndefined { bool operator==(const HostUndefined&) const = default; };
  struct HostNull      { bool operator==(const HostNull&) const = default; };
  using HostValue = std::variant<HostUndefined, HostNull, bool, double, std::string, NodeId>;
  enum class HostStatus : uint8_t { Ok, NoSuchProperty, NotWritable, StaleHandle, WrongType, Throws };

  class HostObject {
   public:
    virtual ~HostObject() = default;
    [[nodiscard]] virtual HostStatus get_property(NodeId self, std::string_view name,
                                                  HostValue& out) const = 0;
    [[nodiscard]] virtual HostStatus set_property(NodeId self, std::string_view name,
                                                  const HostValue& v) = 0;
    [[nodiscard]] virtual HostStatus call_method(NodeId self, std::string_view name,
                                                 const std::vector<HostValue>& args,
                                                 HostValue& out) = 0;
    [[nodiscard]] virtual std::vector<std::string> property_names(NodeId self) const = 0;
    [[nodiscard]] virtual std::vector<std::string> method_names(NodeId self) const = 0;
  };

  class DomHost final : public HostObject {
   public:
    explicit DomHost(Document& doc);
    [[nodiscard]] HostStatus get_property(NodeId, std::string_view, HostValue&) const override;
    [[nodiscard]] HostStatus set_property(NodeId, std::string_view, const HostValue&) override;
    [[nodiscard]] HostStatus call_method(NodeId, std::string_view,
                                         const std::vector<HostValue>&, HostValue&) override;
    [[nodiscard]] std::vector<std::string> property_names(NodeId) const override;
    [[nodiscard]] std::vector<std::string> method_names(NodeId) const override;
    using WriteHook = std::function<WriteOutcome(std::string_view)>;
    void set_write_hook(WriteHook h);
  };
  ```

**La surface exacte, et pas une propriété de plus :**

| | Sur le nœud `Document` | Sur un `Element` | Sur `Text` / `Comment` / `DocumentType` |
|---|---|---|---|
| `property_names` | `nodeType` `nodeName` `parentNode` `firstChild` `nextSibling` `textContent` | idem | idem |
| `method_names` | `appendChild` `removeChild` `createElement` `write` | `getAttribute` `setAttribute` `appendChild` `removeChild` | **aucune** |

⚠️ **`method_names()` est VIDE sur un `Text`, et ce n'est pas de la paresse.** O5 exige que
tout nom **annoncé** réponde `Ok`. `appendChild` sur un nœud Text échouerait toujours
(`Mutation::insert_before` refuse un parent qui n'est ni `Document` ni `Element`) : l'annoncer
rendrait `Throws` et **casserait O5 à chaque exécution**. L'annoncer et le brancher quand même
« pour ressembler au DOM » serait exactement le mensonge que O5 existe pour attraper.

- [ ] **Étape 1 : écrire le test qui échoue**

```cpp
// tests/test_web_host.cpp

#include "web/dom/host.hpp"

#include <string>
#include <vector>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"

using namespace sshos;
using namespace sshos::web;
using namespace sshos::web::dom;

namespace {

// xorshift64*, JAMAIS rand() NI L'HORLOGE : un échec se rejoue depuis sa
// seule graine, et la graine est écrite en dur dans le cas.
struct Rng {
  uint64_t s;
  explicit Rng(uint64_t graine) : s(graine ? graine : 88172645463325252ull) {}
  uint64_t next() {
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return s * 2685821657736338717ull;
  }
  size_t below(size_t n) { return n == 0 ? 0 : static_cast<size_t>(next() % n); }
};

std::string serialize_tree(const Document& d, NodeId n) {
  if (!d.alive(n)) return "";
  std::string out;
  const auto k = d.kind(n);
  if (k == NodeKind::Element) out += "<" + std::string(d.local_name(n).value_or("?")) + ">";
  else if (k == NodeKind::Text) out += "\"" + std::string(d.data(n).value_or("")) + "\"";
  else if (k == NodeKind::Comment) out += "<!--" + std::string(d.data(n).value_or("")) + "-->";
  else if (k == NodeKind::Document) out += "#doc";
  else out += "#dt";
  out += "(";
  for (auto c = d.first_child(n); c; c = d.next_sibling(*c)) out += serialize_tree(d, *c);
  return out + ")";
}

// Un petit arbre : #doc( <html>( <body>( <p>( "bonjour" <b>( "gras" ) ) ) ) )
struct Arbre {
  Document doc;
  NodeId html, body, p, b, texte;
  Arbre() {
    Mutation m(doc);
    html = m.create_element("html", SourceSpan{0, 6});
    body = m.create_element("body", SourceSpan{6, 12});
    p = m.create_element("p", SourceSpan{12, 15});
    texte = m.create_text("bonjour", SourceSpan{15, 22});
    b = m.create_element("b", SourceSpan{22, 25});
    CHECK(m.insert_before(doc.root(), html, kNullNode));
    CHECK(m.insert_before(html, body, kNullNode));
    CHECK(m.insert_before(body, p, kNullNode));
    CHECK(m.insert_before(p, texte, kNullNode));
    CHECK(m.insert_before(p, b, kNullNode));
    CHECK(m.set_attr(p, "id", "para"));
    CHECK(m.set_attr(p, "href", "cible.html"));
  }
};

// Des arguments VALIDES pour chaque méthode annoncée : O5 exige `Ok` sur
// tout nom déclaré, ce qui n'a de sens qu'avec un appel bien formé.
std::vector<HostValue> args_valides(std::string_view nom, NodeId enfant) {
  if (nom == "getAttribute") return {HostValue{std::string("id")}};
  if (nom == "setAttribute") return {HostValue{std::string("data-x")}, HostValue{std::string("1")}};
  if (nom == "appendChild") return {HostValue{enfant}};
  if (nom == "removeChild") return {HostValue{enfant}};
  if (nom == "createElement") return {HostValue{std::string("span")}};
  if (nom == "write") return {HostValue{std::string("<i>x</i>")}};
  return {};
}

}  // namespace

TEST(web_host_every_announced_property_answers_ok) {
  // O5, PREMIER SENS. Une propriété ANNONCÉE et non branchée ne passe pas.
  Arbre a;
  DomHost h(a.doc);
  for (const NodeId n : {a.doc.root(), a.html, a.p, a.texte}) {
    for (const std::string& nom : h.property_names(n)) {
      HostValue v;
      CHECK(h.get_property(n, nom, v) == HostStatus::Ok);
    }
  }
}

TEST(web_host_a_name_that_was_never_announced_is_refused) {
  // O5, SECOND SENS. Une propriété BRANCHÉE et non annoncée ne passe pas
  // non plus. Noms tirés au hasard depuis une graine ÉCRITE EN DUR.
  Arbre a;
  DomHost h(a.doc);
  Rng r(0x5eed'1234'abcd'0001ull);
  const std::string alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_";
  int tires = 0;
  for (int i = 0; i < 2000; ++i) {
    std::string nom;
    const size_t len = 1 + r.below(12);
    for (size_t k = 0; k < len; ++k) nom += alphabet[r.below(alphabet.size())];
    const auto& noms = h.property_names(a.p);
    if (std::find(noms.begin(), noms.end(), nom) != noms.end()) continue;
    ++tires;
    HostValue v;
    CHECK(h.get_property(a.p, nom, v) == HostStatus::NoSuchProperty);
    CHECK(h.set_property(a.p, nom, HostValue{std::string("x")}) == HostStatus::NoSuchProperty);
    HostValue o;
    CHECK(h.call_method(a.p, nom, {}, o) == HostStatus::NoSuchProperty);
  }
  // ⚠️ UN LOT QUI NE TIRE RIEN PASSE AU VERT SANS RIEN VÉRIFIER : la même
  // forme dégénérée que l'axe d'insertion à chaîne vide d'O2. Le lot
  // ÉCHOUE s'il n'a pas tiré.
  CHECK(tires > 1900);
}

TEST(web_host_every_announced_method_answers_ok) {
  Arbre a;
  DomHost h(a.doc);
  h.set_write_hook([](std::string_view) { return WriteOutcome::Written; });
  for (const NodeId n : {a.doc.root(), a.p, a.texte}) {
    for (const std::string& nom : h.method_names(n)) {
      // Un enfant FRAIS pour chaque appel : appendChild puis removeChild
      // sur le même nœud laisserait le second sans parent.
      Mutation m(a.doc);
      const NodeId enfant = m.create_element("span", SourceSpan{});
      if (nom == "removeChild") CHECK(m.insert_before(n, enfant, kNullNode));
      HostValue out;
      CHECK(h.call_method(n, nom, args_valides(nom, enfant), out) == HostStatus::Ok);
    }
  }
}

TEST(web_host_a_declared_property_is_writable_or_says_why) {
  // O5, PROPRIÉTÉ « ÉCRIVABILITÉ DÉCLARÉE » : un lecteur branché sans
  // écrivain SE SIGNALE. Jamais NoSuchProperty sur un nom annoncé.
  Arbre a;
  DomHost h(a.doc);
  for (const NodeId n : {a.doc.root(), a.p, a.texte}) {
    for (const std::string& nom : h.property_names(n)) {
      const HostStatus s = h.set_property(n, nom, HostValue{std::string("v")});
      CHECK(s == HostStatus::Ok || s == HostStatus::NotWritable);
    }
  }
  // ET NotWritable A UN PRODUCTEUR RÉEL, sinon la propriété ci-dessus ne
  // discrimine rien.
  CHECK(h.set_property(a.p, "nodeName", HostValue{std::string("X")}) == HostStatus::NotWritable);
}

TEST(web_host_setting_then_getting_gives_the_value_back) {
  // O5, ALLER-RETOUR. C'est le SEUL appelant de Mutation::set_data() au J2
  // (§15.1, n° 5) -- une orpheline EN CHAÎNE, et il faut le dire ainsi.
  Arbre a;
  DomHost h(a.doc);
  CHECK(h.set_property(a.texte, "textContent", HostValue{std::string("autre")}) == HostStatus::Ok);
  HostValue v;
  CHECK(h.get_property(a.texte, "textContent", v) == HostStatus::Ok);
  CHECK_EQ(std::get<std::string>(v), std::string("autre"));

  // Sur un ÉLÉMENT : les enfants sont remplacés par un seul nœud Text.
  CHECK(h.set_property(a.p, "textContent", HostValue{std::string("neuf")}) == HostStatus::Ok);
  HostValue w;
  CHECK(h.get_property(a.p, "textContent", w) == HostStatus::Ok);
  CHECK_EQ(std::get<std::string>(w), std::string("neuf"));
  CHECK(!a.doc.alive(a.b));   // <b> a été retiré ET détruit par clear_children
}

TEST(web_host_a_wrong_type_is_named_not_coerced) {
  Arbre a;
  DomHost h(a.doc);
  CHECK(h.set_property(a.texte, "textContent", HostValue{42.0}) == HostStatus::WrongType);
  HostValue out;
  CHECK(h.call_method(a.p, "getAttribute", {HostValue{true}}, out) == HostStatus::WrongType);
  CHECK(h.call_method(a.p, "getAttribute", {}, out) == HostStatus::WrongType);
}

TEST(web_host_a_stale_handle_is_rejected_by_all_three_verbs) {
  // O5, POIGNÉES PÉRIMÉES, SOUS ASan. C'est la SECONDE fois que `gen`
  // paie : une référence gardée à travers un destroy() puis un recyclage
  // est REJETÉE au lieu de lire un AUTRE élément.
  Arbre a;
  DomHost h(a.doc);
  const NodeId mort = a.b;
  {
    Mutation m(a.doc);
    CHECK(m.remove(mort));
    CHECK(m.destroy(mort));
    // ET ON RECYCLE LE CRÉNEAU : sans ce second create_element, le cas
    // vérifierait « index hors bornes », pas « génération discordante ».
    const NodeId neuf = m.create_element("i", SourceSpan{});
    CHECK(neuf.valid());
    CHECK(neuf != mort);
    CHECK(m.insert_before(a.p, neuf, kNullNode));
  }
  HostValue v;
  CHECK(h.get_property(mort, "nodeName", v) == HostStatus::StaleHandle);
  CHECK(h.set_property(mort, "textContent", HostValue{std::string("x")}) == HostStatus::StaleHandle);
  HostValue o;
  CHECK(h.call_method(mort, "getAttribute", {HostValue{std::string("id")}}, o)
        == HostStatus::StaleHandle);
  CHECK(h.property_names(mort).empty());
  CHECK(h.method_names(mort).empty());
}

TEST(web_host_reads_the_same_thing_the_document_does) {
  // O5, LE DIFFÉRENTIEL -- gratuit, parce que la seconde implémentation
  // EXISTE DÉJÀ. Sans lui, la moitié des propriétés n'a pour tout oracle
  // que « rend Ok ».
  Arbre a;
  DomHost h(a.doc);
  for (const NodeId n : {a.doc.root(), a.html, a.body, a.p, a.b, a.texte}) {
    HostValue v;
    CHECK(h.get_property(n, "firstChild", v) == HostStatus::Ok);
    const auto attendu = a.doc.first_child(n);
    if (attendu) CHECK(std::get<NodeId>(v) == *attendu);
    else CHECK(std::holds_alternative<HostNull>(v));

    HostValue p;
    CHECK(h.get_property(n, "parentNode", p) == HostStatus::Ok);
    const auto pa = a.doc.parent(n);
    if (pa) CHECK(std::get<NodeId>(p) == *pa);
    else CHECK(std::holds_alternative<HostNull>(p));

    if (a.doc.kind(n) == NodeKind::Element) {
      HostValue nn;
      CHECK(h.get_property(n, "nodeName", nn) == HostStatus::Ok);
      std::string majuscule(a.doc.local_name(n).value_or(""));
      for (char& c : majuscule) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      CHECK_EQ(std::get<std::string>(nn), majuscule);
    }
  }
}

TEST(web_host_append_child_builds_the_same_tree_as_the_door_does) {
  // LE DIFFÉRENTIEL DE LA PORTE : call_method(appendChild) doit produire
  // le MÊME arbre sérialisé que Mutation::insert_before(n, c, kNullNode).
  Arbre a;
  DomHost h(a.doc);
  NodeId ajoute;
  {
    Mutation m(a.doc);
    ajoute = m.create_element("em", SourceSpan{});
  }
  HostValue out;
  CHECK(h.call_method(a.p, "appendChild", {HostValue{ajoute}}, out) == HostStatus::Ok);
  const std::string par_le_pont = serialize_tree(a.doc, a.doc.root());

  Arbre b;
  {
    Mutation m(b.doc);
    const NodeId em = m.create_element("em", SourceSpan{});
    CHECK(m.insert_before(b.p, em, kNullNode));
  }
  CHECK_EQ(par_le_pont, serialize_tree(b.doc, b.doc.root()));
}

TEST(web_host_replaying_its_writes_rebuilds_the_same_tree) {
  // LE REJEU DE LA PORTE. Un journal des OPÉRATIONS COMPLÈTES, rejoué
  // dans un Document neuf par la porte directe : si une écriture de
  // DomHost passait ailleurs que par Mutation, le rejeu DIVERGERAIT.
  struct Op { std::string verbe, a, b; };
  std::vector<Op> journal;

  Document doc;
  DomHost h(doc);
  {
    Mutation m(doc);
    const NodeId racine = m.create_element("html", SourceSpan{});
    CHECK(m.insert_before(doc.root(), racine, kNullNode));
    HostValue cree;
    CHECK(h.call_method(doc.root(), "createElement", {HostValue{std::string("p")}}, cree)
          == HostStatus::Ok);
    journal.push_back({"create", "p", ""});
    CHECK(h.call_method(racine, "appendChild", {cree}, cree) == HostStatus::Ok);
    journal.push_back({"append", "", ""});
    CHECK(h.call_method(std::get<NodeId>(cree), "setAttribute",
                        {HostValue{std::string("id")}, HostValue{std::string("z")}}, cree)
          == HostStatus::Ok);
    journal.push_back({"attr", "id", "z"});
  }

  Document rejeu;
  {
    Mutation m(rejeu);
    const NodeId racine = m.create_element("html", SourceSpan{});
    CHECK(m.insert_before(rejeu.root(), racine, kNullNode));
    NodeId dernier;
    for (const Op& o : journal) {
      if (o.verbe == "create") dernier = m.create_element(o.a, SourceSpan{});
      else if (o.verbe == "append") CHECK(m.insert_before(racine, dernier, kNullNode));
      else CHECK(m.set_attr(dernier, o.a, o.b));
    }
  }
  CHECK_EQ(serialize_tree(doc, doc.root()), serialize_tree(rejeu, rejeu.root()));
}

TEST(web_host_write_reports_the_quota_instead_of_swallowing_it) {
  // LE CROCHET EST UN std::function : le cas lui fait rendre CHACUNE des
  // trois issues, y compris celle que le J2 n'a AUCUN moyen de produire
  // pour de vrai (kMaxWrittenBytes vaut 8 Mio et n'a pas d'écrivain).
  // C'est ce qui donne à la troisième branche un cas plutôt qu'un vœu.
  Document doc;
  DomHost h(doc);
  HostValue out;

  // Sans crochet du tout : NOMMÉ, jamais un silence.
  CHECK(h.call_method(doc.root(), "write", {HostValue{std::string("x")}}, out)
        == HostStatus::Throws);

  h.set_write_hook([](std::string_view) { return WriteOutcome::Written; });
  CHECK(h.call_method(doc.root(), "write", {HostValue{std::string("x")}}, out) == HostStatus::Ok);

  h.set_write_hook([](std::string_view) { return WriteOutcome::NoInsertionPoint; });
  // PAS UNE ERREUR : au J3 c'est ici que le document.open() implicite
  // s'insère, et rendre Throws obligerait le J3 à le défaire.
  CHECK(h.call_method(doc.root(), "write", {HostValue{std::string("x")}}, out) == HostStatus::Ok);

  h.set_write_hook([](std::string_view) { return WriteOutcome::Quota; });
  CHECK(h.call_method(doc.root(), "write", {HostValue{std::string("x")}}, out)
        == HostStatus::Throws);
}
```

```cpp
// tests/test_web_reentrance.cpp -- LA RÉPÉTITION GÉNÉRALE DU J3, AU J2,
// SANS INTERPRÈTE.
//
// ⚠️ DÉVIATION DÉCLARÉE PAR RAPPORT AU §16.2 DE LA SPEC, QUI ÉCRIT
// « HtmlPage charge … layout() -> AwaitingScript ». C'EST IMPOSSIBLE :
// HtmlPage::layout() REPREND le script LUI-MÊME, dans la même itération
// (§7.6), donc un cas qui passerait par layout() n'aurait AUCUN instant où
// écrire au point d'insertion. Au J3 c'est bind::run_script() qui occupera
// cet instant, DEDANS ; au J2 c'est ce cas qui l'occupe, DEHORS. L'autre
// issue aurait été d'ajouter à HtmlPage un crochet de test qui n'existe que
// pour ce cas -- un crochet de test dans un corps de production est
// exactement ce que ce dépôt punit. Les huit étapes du §16.2 sont TOUTES
// vérifiées ci-dessous ; seule la porte d'entrée change.

#include <string>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/host.hpp"
#include "web/dom/mutation.hpp"
#include "web/html/parser.hpp"
#include "web/paint/display_list.hpp"
#include "web/paint/reading_mode.hpp"

using namespace sshos;
using namespace sshos::web;

TEST(web_reentrance_a_write_from_the_host_bridge_lands_in_the_document) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser parser(mut, doc.root());
  dom::DomHost host(doc);

  // LE PONT, ET IL EST INSTALLÉ ICI PARCE QUE SON APPELANT DE PRODUCTION
  // (HtmlPage) ARRIVE AU J3 : c'est l'entrée n° 3 de l'inventaire du §15.1.
  host.set_write_hook(
      [&parser](std::string_view s) { return parser.document_write(s); });

  // 1. LE DOCUMENT EST ALIMENTÉ EN ENTIER puis CLOS : la queue après le
  //    <script> est déjà en tampon et NON CONSOMMÉE. C'est la seule forme
  //    où le point d'insertion a un ailleurs où se tromper.
  const std::string src = "<body><p>a<script>W</script>b</p></body>";
  parser.append(src);
  parser.close();

  Interrupt in;
  // 2. SUSPENSION RÉELLE, et le script porté.
  CHECK(parser.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK_EQ(parser.pending_script().text, std::string("W"));

  // Les étendues source AVANT l'écriture, pour l'étape 6.
  dom::NodeId le_p = dom::kNullNode;
  for (auto c = doc.first_child(doc.root()); c && !le_p.valid(); c = doc.next_sibling(*c)) {
    for (auto d = doc.first_child(*c); d && !le_p.valid(); d = doc.next_sibling(*d)) {
      for (auto e = doc.first_child(*d); e && !le_p.valid(); e = doc.next_sibling(*e)) {
        if (doc.local_name(*e).value_or("") == "p") le_p = *e;
      }
    }
  }
  REQUIRE(le_p.valid());
  const dom::SourceSpan span_p_avant = doc.span(le_p).value_or(dom::SourceSpan{});
  dom::NodeId le_a = dom::kNullNode;
  for (auto c = doc.first_child(le_p); c; c = doc.next_sibling(*c)) {
    if (doc.kind(*c) == dom::NodeKind::Text) { le_a = *c; break; }
  }
  REQUIRE(le_a.valid());
  const dom::SourceSpan span_a_avant = doc.span(le_a).value_or(dom::SourceSpan{});
  const uint64_t marque_avant = doc.subtree_modified(le_p);

  // 3. LE CAS PASSE PAR LE PONT, PAS PAR L'ANALYSEUR : c'est ce que le J3
  //    fera, à l'octet près.
  HostValue sortie;
  CHECK(host.call_method(doc.root(), "write",
                         {HostValue{std::string("<b>ins</b>")}}, sortie) == HostStatus::Ok);

  // 4. REPRISE, puis l'analyse va au bout.
  parser.resume_after_script();
  while (parser.pump(in) != html::ParseStatus::Done) { /* jusqu'au bout */ }
  CHECK(!parser.has_insertion_point());

  // 5. L'ARBRE PORTE L'INSERTION, À SA PLACE.
  bool b_trouve = false;
  for (auto c = doc.first_child(le_p); c; c = doc.next_sibling(*c)) {
    if (doc.local_name(*c).value_or("") == "b") b_trouve = true;
  }
  CHECK(b_trouve);

  // 6. LE THÉORÈME DE STABILITÉ (§4.6) : toute étendue DÉJÀ remise au DOM
  //    désigne un octet de [0, pos_), et toute insertion se fait à un
  //    indice >= pos_. Elles ne bougent donc PAS.
  CHECK_EQ(doc.span(le_p).value_or(dom::SourceSpan{}).begin, span_p_avant.begin);
  CHECK_EQ(doc.span(le_a).value_or(dom::SourceSpan{}).begin, span_a_avant.begin);
  CHECK_EQ(doc.span(le_a).value_or(dom::SourceSpan{}).end, span_a_avant.end);

  // 7. LA MARQUE A RENDU PÉRIMÉ LE BLOC DU <p>, ET ELLE EST MONOTONE.
  CHECK(doc.subtree_modified(le_p) > marque_avant);

  // 8. LA LISTE REND LE TEXTE, TAGS RÉSOLUS -- ce n'est PAS
  //    source.substr(a, b - a).
  paint::ReadingModeBuilder builder;
  paint::DisplayList liste;
  CHECK(builder.rebuild(doc, 60, in, liste) == Halt::Done);
  const std::string vu = liste.text_in_range(0, src.size() + 32);
  CHECK(vu.find("a") != std::string::npos);
  CHECK(vu.find("ins") != std::string::npos);
  CHECK(vu.find("b</b>") == std::string::npos);   // jamais la balise
  CHECK(vu.find("<script>") == std::string::npos);
}

TEST(web_reentrance_does_not_replace_the_two_oracles_it_cannot_see) {
  // ⚠️ ÉCRIT ICI PARCE QU'UN LECTEUR CROIRAIT LE CONTRAIRE : ce fichier ne
  // met en page qu'UNE fois, à `cols` CONSTANT (il ne remplace donc pas
  // web_paint_reading_mode_a_width_change_rebuilds_every_block), et il n'a
  // qu'UN bloc et qu'UNE écriture (il ne remplace donc pas O2). Ce cas-ci
  // ne fait qu'épingler la seconde moitié : une SECONDE écriture, au même
  // point d'insertion, sort DANS L'ORDRE.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser parser(mut, doc.root());
  dom::DomHost host(doc);
  host.set_write_hook([&parser](std::string_view s) { return parser.document_write(s); });

  parser.append("<body><p>a<script>W</script></p></body>");
  parser.close();
  Interrupt in;
  CHECK(parser.pump(in) == html::ParseStatus::AwaitingScript);

  // « <b> » PUIS « gras » DOIT SORTIR « <b>gras », JAMAIS « gras<b> » :
  // le point d'insertion AVANCE de utf8.size() après chaque écriture.
  // DEUX des trois conceptions ont fait exactement cette faute.
  HostValue o;
  CHECK(host.call_method(doc.root(), "write", {HostValue{std::string("<b>")}}, o)
        == HostStatus::Ok);
  CHECK(host.call_method(doc.root(), "write", {HostValue{std::string("gras")}}, o)
        == HostStatus::Ok);
  parser.resume_after_script();
  while (parser.pump(in) != html::ParseStatus::Done) { /* jusqu'au bout */ }

  paint::ReadingModeBuilder builder;
  paint::DisplayList liste;
  CHECK(builder.rebuild(doc, 60, in, liste) == Halt::Done);
  const std::string vu = liste.text_in_range(0, 4096);
  const size_t i_a = vu.find("a");
  const size_t i_gras = vu.find("gras");
  REQUIRE(i_a != std::string::npos);
  REQUIRE(i_gras != std::string::npos);
  CHECK(i_a < i_gras);
}
```

- [ ] **Étape 2 : le lancer et constater l'échec**

Lancer : `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_host_`
puis `./build-release/termos_tests web_reentrance_`

Attendu : **ÉCHEC de compilation** — « `fatal error: web/dom/host.hpp: No such file or
directory` ». Une fois l'en-tête posé et `host.cpp` réduit à des corps qui rendent
`HostStatus::NoSuchProperty` partout, l'échec devient
« `FAIL tests/test_web_host.cpp:… CHECK(h.get_property(n, nom, v) == HostStatus::Ok)` » sur
**chacune** des six propriétés annoncées, et
« `FAIL tests/test_web_reentrance.cpp:… CHECK(host.call_method(doc.root(), "write", …) ==
HostStatus::Ok)` ».

- [ ] **Étape 3 : l'implémentation minimale**

```cpp
// src/web/dom/host.cpp

namespace sshos::web::dom {
namespace {

// LES CONSTANTES nodeType DU DOM, ÉCRITES UNE FOIS. Un `int` nu à cinq
// endroits finirait par diverger d'un endroit.
double node_type_of(NodeKind k) {
  switch (k) {
    case NodeKind::Element:      return 1.0;
    case NodeKind::Text:         return 3.0;
    case NodeKind::Comment:      return 8.0;
    case NodeKind::Document:     return 9.0;
    case NodeKind::DocumentType: return 10.0;
  }
  return 0.0;   // inatteignable : -Wswitch ferme l'énumération
}

std::string upper_ascii(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out;
}

// LE TEXTE D'UN SOUS-ARBRE, dans l'ordre du document.
void collect_text(const Document& d, NodeId n, std::string& out) {
  if (d.kind(n) == NodeKind::Text) { out += d.data(n).value_or(""); return; }
  for (auto c = d.first_child(n); c; c = d.next_sibling(*c)) collect_text(d, *c, out);
}

const std::string* as_string(const HostValue& v) { return std::get_if<std::string>(&v); }

}  // namespace

DomHost::DomHost(Document& doc) : doc_(&doc) {}
void DomHost::set_write_hook(WriteHook h) { write_ = std::move(h); }

std::vector<std::string> DomHost::property_names(NodeId self) const {
  // UNE POIGNÉE MORTE N'ANNONCE RIEN : c'est ce qui rend l'équivalence
  // d'O5 VRAIE sur un nœud détruit -- « pour tout nom annoncé, Ok » est
  // vide, et les trois verbes rendent StaleHandle.
  if (!doc_->alive(self)) return {};
  return {"nodeType", "nodeName", "parentNode", "firstChild", "nextSibling", "textContent"};
}

std::vector<std::string> DomHost::method_names(NodeId self) const {
  if (!doc_->alive(self)) return {};
  const NodeKind k = doc_->kind(self).value_or(NodeKind::Comment);
  if (k == NodeKind::Document) return {"appendChild", "removeChild", "createElement", "write"};
  if (k == NodeKind::Element) return {"getAttribute", "setAttribute", "appendChild", "removeChild"};
  // ⚠️ VIDE, ET C'EST LA RÈGLE D'O5 QUI LE DÉCIDE : appendChild sur un
  // nœud Text échouerait TOUJOURS (insert_before refuse un parent qui
  // n'est ni Document ni Element). L'annoncer ferait échouer O5 à chaque
  // exécution ; l'annoncer sans le brancher serait pire.
  return {};
}

HostStatus DomHost::get_property(NodeId self, std::string_view name, HostValue& out) const {
  if (!doc_->alive(self)) return HostStatus::StaleHandle;
  const NodeKind k = *doc_->kind(self);

  // ⚠️ AUCUNE PRÉ-VÉRIFICATION D'APPARTENANCE À property_names() ICI, ET
  // C'EST DÉLIBÉRÉ. Router la lecture PAR la liste rendrait le second sens
  // d'O5 -- « branché et non annoncé ne passe pas » -- INFALSIFIABLE : le
  // cas ne pourrait plus jamais échouer, donc il ne prouverait plus rien.
  // Les deux sens restent vivants parce que les deux tables sont écrites
  // séparément et comparées par le fuzzeur.
  if (name == "nodeType") { out = HostValue{node_type_of(k)}; return HostStatus::Ok; }
  if (name == "nodeName") {
    if (k == NodeKind::Element) out = HostValue{upper_ascii(doc_->local_name(self).value_or(""))};
    else if (k == NodeKind::Text) out = HostValue{std::string("#text")};
    else if (k == NodeKind::Comment) out = HostValue{std::string("#comment")};
    else if (k == NodeKind::Document) out = HostValue{std::string("#document")};
    else out = HostValue{std::string(doc_->local_name(self).value_or(""))};
    return HostStatus::Ok;
  }
  if (name == "parentNode") {
    const auto p = doc_->parent(self);
    out = p ? HostValue{*p} : HostValue{HostNull{}};
    return HostStatus::Ok;
  }
  if (name == "firstChild") {
    const auto c = doc_->first_child(self);
    out = c ? HostValue{*c} : HostValue{HostNull{}};
    return HostStatus::Ok;
  }
  if (name == "nextSibling") {
    const auto s = doc_->next_sibling(self);
    out = s ? HostValue{*s} : HostValue{HostNull{}};
    return HostStatus::Ok;
  }
  if (name == "textContent") {
    if (k == NodeKind::DocumentType) { out = HostValue{HostNull{}}; return HostStatus::Ok; }
    std::string t;
    collect_text(*doc_, self, t);
    out = HostValue{std::move(t)};
    return HostStatus::Ok;
  }
  return HostStatus::NoSuchProperty;
}

HostStatus DomHost::set_property(NodeId self, std::string_view name, const HostValue& v) {
  if (!doc_->alive(self)) return HostStatus::StaleHandle;
  if (name == "nodeType" || name == "nodeName" || name == "parentNode" ||
      name == "firstChild" || name == "nextSibling") {
    return HostStatus::NotWritable;
  }
  if (name != "textContent") return HostStatus::NoSuchProperty;

  const std::string* s = as_string(v);
  if (s == nullptr) return HostStatus::WrongType;
  const NodeKind k = *doc_->kind(self);
  if (k == NodeKind::Document || k == NodeKind::DocumentType) return HostStatus::NotWritable;

  // UNE Mutation PAR APPEL (§8.4, n° 3) : JavaScript écrira, au J3,
  // littéralement par la même porte que le constructeur d'arbre. C'est
  // aussi ce qui rend vrai le grep de revue « exactement deux fichiers de
  // src/ construisent une dom::Mutation ».
  Mutation mut(*doc_);
  if (k == NodeKind::Text || k == NodeKind::Comment) {
    const SourceSpan sp = doc_->span(self).value_or(SourceSpan{});
    return mut.set_data(self, *s, sp) ? HostStatus::Ok : HostStatus::Throws;
  }
  mut.clear_children(self);
  if (s->empty()) return HostStatus::Ok;
  const NodeId t = mut.create_text(*s, doc_->span(self).value_or(SourceSpan{}));
  if (!t.valid()) return HostStatus::Throws;          // kMaxNodes : un REFUS, pas une mort
  return mut.insert_before(self, t, kNullNode) ? HostStatus::Ok : HostStatus::Throws;
}

HostStatus DomHost::call_method(NodeId self, std::string_view name,
                                const std::vector<HostValue>& args, HostValue& out) {
  if (!doc_->alive(self)) return HostStatus::StaleHandle;
  const NodeKind k = *doc_->kind(self);
  Mutation mut(*doc_);

  if (name == "getAttribute") {
    if (k != NodeKind::Element) return HostStatus::NoSuchProperty;
    if (args.size() != 1 || as_string(args[0]) == nullptr) return HostStatus::WrongType;
    const auto a = doc_->attr(self, *as_string(args[0]));
    out = a ? HostValue{std::string(*a)} : HostValue{HostNull{}};
    return HostStatus::Ok;
  }
  if (name == "setAttribute") {
    if (k != NodeKind::Element) return HostStatus::NoSuchProperty;
    if (args.size() != 2 || as_string(args[0]) == nullptr || as_string(args[1]) == nullptr) {
      return HostStatus::WrongType;
    }
    if (!mut.set_attr(self, *as_string(args[0]), *as_string(args[1]))) return HostStatus::Throws;
    out = HostValue{HostUndefined{}};
    return HostStatus::Ok;
  }
  if (name == "appendChild") {
    if (k != NodeKind::Element && k != NodeKind::Document) return HostStatus::NoSuchProperty;
    if (args.size() != 1 || !std::holds_alternative<NodeId>(args[0])) return HostStatus::WrongType;
    const NodeId c = std::get<NodeId>(args[0]);
    if (!doc_->alive(c)) return HostStatus::StaleHandle;
    // insert_before() REND FAUX sur un cycle, une poignée morte, un parent
    // impossible : c'est une exception DOM (HierarchyRequestError), donc
    // Throws -- jamais un silence.
    if (!mut.insert_before(self, c, kNullNode)) return HostStatus::Throws;
    out = HostValue{c};
    return HostStatus::Ok;
  }
  if (name == "removeChild") {
    if (k != NodeKind::Element && k != NodeKind::Document) return HostStatus::NoSuchProperty;
    if (args.size() != 1 || !std::holds_alternative<NodeId>(args[0])) return HostStatus::WrongType;
    const NodeId c = std::get<NodeId>(args[0]);
    if (!doc_->alive(c)) return HostStatus::StaleHandle;
    if (doc_->parent(c) != std::optional<NodeId>(self)) return HostStatus::Throws;
    if (!mut.remove(c)) return HostStatus::Throws;
    out = HostValue{c};
    return HostStatus::Ok;
  }
  if (name == "createElement") {
    if (k != NodeKind::Document) return HostStatus::NoSuchProperty;
    if (args.size() != 1 || as_string(args[0]) == nullptr) return HostStatus::WrongType;
    const NodeId e = mut.create_element(*as_string(args[0]), SourceSpan{});
    if (!e.valid()) return HostStatus::Throws;       // kMaxNodes atteint
    out = HostValue{e};
    return HostStatus::Ok;
  }
  if (name == "write") {
    if (k != NodeKind::Document) return HostStatus::NoSuchProperty;
    if (args.size() != 1 || as_string(args[0]) == nullptr) return HostStatus::WrongType;
    // ⚠️ SANS CROCHET, C'EST NOMMÉ : un document.write sans analyseur
    // derrière n'est pas une non-opération silencieuse.
    if (!write_) return HostStatus::Throws;
    const WriteOutcome o = write_(*as_string(args[0]));
    out = HostValue{HostUndefined{}};
    // ⚠️ NoInsertionPoint N'EST PAS UNE ERREUR : au J3 c'est ici que le
    // document.open() implicite s'insère, et rendre Throws obligerait le
    // J3 à le défaire dans chaque liaison écrite d'ici là.
    if (o == WriteOutcome::Quota) return HostStatus::Throws;
    return HostStatus::Ok;
  }
  return HostStatus::NoSuchProperty;
}

}  // namespace sshos::web::dom
```

⚠️ **Le `WriteHook` nomme `WriteOutcome`, qui vit dans `web/dom`** (`write_outcome.hpp`,
en-tête feuille) **et surtout pas dans `web/html`** : le nommer depuis ici créerait l'arête
`web/dom → web/html` que ce `std::function` existe précisément pour éviter, et
`couches.py --strict` la rejetterait à la première exécution.

⚠️ **Gardes à discriminer en les RETIRANT réellement** : les cinq `if (!doc_->alive(…))
return StaleHandle;` ; le `if (s == nullptr) return WrongType;` ; le
`if (doc_->parent(c) != self) return Throws;` de `removeChild` ; le `if (!write_)`. Chacune
10 à 20 fois. **Celle qu'aucun cas ne discrimine se déclare telle dans le rapport.**

- [ ] **Étape 4 : le relancer et constater le succès**

```bash
cmake --build build-release -j"$(nproc)" \
  && ./build-release/termos_tests web_host_ && ./build-release/termos_tests web_reentrance_
# LES POIGNÉES PÉRIMÉES SE VÉRIFIENT SOUS ASan : la campagne de mutation ne
# compile qu'en Release et ne verra JAMAIS ces défauts-là.
cmake --build build-debug -j"$(nproc)" && ./build-debug/termos_tests web_
python3 tools/couches.py --strict     # aucune arête web/dom -> web/html
grep -rn "Mutation [A-Za-z_]\+(" src/ --include=*.cpp | grep -v "src/web/dom/mutation.cpp"
# ATTENDU : exactement deux fichiers -- web/html/tree_builder.cpp et web/dom/host.cpp.
# Un troisième est un défaut de conception, pas une opinion.
```

- [ ] **Étape 5 : commiter**

```bash
git add src/web/dom/host.hpp src/web/dom/host.cpp \
        tests/test_web_host.cpp tests/test_web_reentrance.cpp
git commit -m "feat(navigateur): le protocole d'objet hote, et les quatre coutures qui composent"
```

---

## Tâche 11 : la navigation — le clic sur `a[href]`, le fragment, l'historique, le vrai titre

Le chrome `< > ⟲` et `parse_url(entrée, base)` **existent depuis le J1** : c'est du
branchement, pas de la construction. Cette tâche fait passer le jalon de « un fichier
s'affiche » à « **on navigue** dans des pages locales, à la souris », et elle retire **trois
sites morts** de l'App.

⚠️ **Le clic sur `a[href]` appelle `doc_.attr(n, "href")` DIRECTEMENT, jamais
`DomHost::get_property()`.** Le gestionnaire de clic est du C++ ; passer par le pont serait de
la **cérémonie**, et un appelant de cérémonie ne prouve rien — §9 bis de `REPRISE.md`, défaut
n° 10 : *« un test qui appelle la méthode lui-même ne teste jamais son appelant »*.

⚠️ **DÉVIATION DÉCLARÉE : `Page` gagne TROIS virtuelles, pas une.** Le §3 de la spec écrit
« une virtuelle de plus : `link_at()` », mais il a été écrit avant que le §12.2 (le fragment)
et le §12.5 (le `<title>`) ne soient détaillés. Les deux traversent le DOM, et `RendererCore`
**ne voit pas le DOM** : il ne tient qu'un `std::unique_ptr<Page>`. Les faire chez l'appelant
exigerait un `dynamic_cast<HtmlPage*>` en production — une seconde porte, exactement ce que ce
jalon ferme partout ailleurs. Les deux ajoutées sont `row_of_fragment()` et `title()`, chacune
avec son repli trivial sur `PlainTextPage`. **La déviation se répète dans le rapport de tâche.**

**Fichiers :**
- Modifier : `src/web/engine/page.hpp` — trois virtuelles pures, `#include "web/url/url.hpp"`
- Modifier : `src/web/engine/page.cpp` — les trois replis de `PlainTextPage`
- Modifier : `src/web/engine/html_page.hpp`, `src/web/engine/html_page.cpp` — les trois corps réels
- Modifier : `src/web/wire/wire.hpp` — `HistoryBack`, `HistoryForward`, la variante `ToEngine`
- Modifier : `src/web/wire/wire.cpp` — `ToTag::HistoryBack = 9`, `HistoryForward = 10`
- Modifier : `src/web/renderer/renderer.hpp` — `TabState::back`, `::forward`, `::pending_fragment`
- Modifier : `src/web/renderer/renderer.cpp` — la branche `Press`, l'historique, le fragment, le titre
- Modifier : `src/apps/browser/browser.cpp:363`, `:458-462`, `:552-554` — les trois sites morts
- Modifier : `src/apps/browser/urlbar.cpp:93` — la clause « l'historique arrive au J7 » tombe
- Test : `tests/test_web_wire.cpp`, `tests/test_web_page.cpp`, `tests/test_web_renderer.cpp`, `tests/test_browser.cpp`

**Interfaces :**

- Consomme :
  ```cpp
  // web/url/url.hpp (J1)
  struct Url { std::string scheme, username, password, host, port, path, query, fragment;
               bool has_host = false, has_query = false, has_fragment = false;
               [[nodiscard]] std::string serialize() const; };
  [[nodiscard]] std::optional<Url> parse_url(std::string_view input, const Url* base = nullptr);

  // web/wire/wire.hpp (J1)
  struct MouseIn { TabId tab; uint32_t in_seq; uint8_t action; uint8_t button;
                   uint16_t x; uint16_t y; uint8_t mods; };
  struct Status { TabId tab = 0; uint32_t in_seq = 0; std::string title; std::string url; };
  inline constexpr size_t kMaxUrlBytes = 64u * 1024u;
  inline constexpr size_t kMaxTitleBytes = 4u * 1024u;
  enum class MouseAction : uint8_t { Press, Release, Motion, WheelUp, WheelDown };  // input/events.hpp

  // web/paint/display_list.hpp (tâche 8) -- SANS APPELANT DE PRODUCTION avant celle-ci
  [[nodiscard]] dom::NodeId DisplayList::node_at(uint16_t x, uint32_t abs_row) const;
  [[nodiscard]] uint32_t DisplayList::height() const;
  [[nodiscard]] const paint::RowLine& DisplayList::row(uint32_t y) const;

  // web/dom/document.hpp (tâches 2, 3) -- element_by_id, title et base_url reçoivent
  // ICI leur premier appelant de production
  [[nodiscard]] NodeId Document::element_by_id(std::string_view id) const;
  [[nodiscard]] std::string_view Document::title() const;
  [[nodiscard]] const Url& Document::base_url() const;
  [[nodiscard]] std::optional<SourceSpan> Document::span(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> Document::attr(NodeId n, std::string_view name) const;
  [[nodiscard]] std::optional<NodeId> Document::parent(NodeId n) const;

  // web/engine (tâches 1, 2)
  enum class Halt : uint8_t { Done, Stopped };
  [[nodiscard]] std::unique_ptr<Page> make_page(const Response& resp, const Url& base);
  ```

- Produit :
  ```cpp
  // src/web/engine/page.hpp -- trois virtuelles pures de plus sur Page
  [[nodiscard]] virtual std::optional<Url> link_at(uint16_t x, uint16_t y,
                                                   uint32_t scroll) const = 0;
  [[nodiscard]] virtual std::optional<uint32_t> row_of_fragment(std::string_view id) const = 0;
  [[nodiscard]] virtual std::string_view title() const = 0;

  // src/web/wire/wire.hpp
  struct HistoryBack    { TabId tab = 0; };
  struct HistoryForward { TabId tab = 0; };
  using ToEngine = std::variant<Open, Close, Navigate, Viewport, KeyIn, MouseIn,
                                Credit, Stop, HistoryBack, HistoryForward>;

  // src/web/renderer/renderer.hpp -- TabState
  std::vector<Url> back;
  std::vector<Url> forward;
  std::optional<std::string> pending_fragment;
  ```

- [ ] **Étape 1 : écrire le test qui échoue**

```cpp
// tests/test_web_wire.cpp -- ajouts

TEST(web_wire_carries_the_two_history_messages_both_ways) {
  // DEUX STRUCTS PLUTÔT QU'UN HistoryGo{int32_t delta} : le delta n'aurait
  // que ±1 comme producteur, et un intervalle inatteignable est la même
  // faute en plus petit.
  for (const ToEngine& m : {ToEngine{HistoryBack{7}}, ToEngine{HistoryForward{7}}}) {
    ToEngineDecoder d;
    d.feed(encode(m));
    const auto vu = d.next();
    REQUIRE(vu.has_value());
    CHECK(!d.failed());
    if (std::holds_alternative<HistoryBack>(m)) {
      REQUIRE(std::holds_alternative<HistoryBack>(*vu));
      CHECK_EQ(std::get<HistoryBack>(*vu).tab, uint32_t(7));
    } else {
      REQUIRE(std::holds_alternative<HistoryForward>(*vu));
      CHECK_EQ(std::get<HistoryForward>(*vu).tab, uint32_t(7));
    }
  }
}

TEST(web_wire_refuses_a_history_frame_with_a_trailing_byte) {
  // MÊME DISCIPLINE QUE LES HUIT AUTRES : un corps qui ne s'épuise pas
  // exactement est un pair qui n'est pas celui qu'on a lancé.
  std::string trame = encode(ToEngine{HistoryBack{1}});
  trame += '\0';   // le corps est intact, mais un octet de trop suit DANS le flux
  ToEngineDecoder d;
  d.feed(trame);
  (void)d.next();
  // L'octet surnuméraire ouvre une seconde trame tronquée : le décodeur
  // n'invente rien et ne rend rien de plus.
  CHECK(!d.next().has_value());
}
```

```cpp
// tests/test_web_page.cpp -- ajouts

namespace {
// Une base file: pour les cas HtmlPage. Écrite à la main plutôt que par
// parse_url() : ce fichier teste la page, pas l'analyseur d'URL.
Url base_fichier(std::string chemin) {
  Url u;
  u.scheme = "file";
  u.has_host = true;
  u.path = std::move(chemin);
  return u;
}
// La position (x, y) de la première cellule d'un mot dans la page peinte.
bool cellule_du_mot(const HtmlPage& p, uint16_t cols, uint16_t rows,
                    std::string_view mot, uint16_t& x, uint16_t& y) {
  Grid g;
  g.cols = cols;
  g.rows = rows;
  p.paint(g, 0, rows);
  for (uint16_t ligne = 0; ligne < rows; ++ligne) {
    const std::string t = row_text(g, ligne);
    const size_t i = t.find(mot);
    if (i == std::string::npos) continue;
    x = static_cast<uint16_t>(i);
    y = ligne;
    return true;
  }
  return false;
}
}  // namespace

TEST(web_page_plain_text_has_no_links_no_fragments_and_no_title) {
  // LES TROIS REPLIS, ÉPINGLÉS. Sans eux, un clic dans un fichier texte
  // naviguerait quelque part.
  PlainTextPage p("bonjour\nhttp://exemple.invalide/ ceci n'est pas un lien\n");
  Interrupt in;
  CHECK(p.layout(40, in) == Halt::Done);
  CHECK(!p.link_at(0, 0, 0).has_value());
  CHECK(!p.link_at(5, 1, 0).has_value());
  CHECK(!p.row_of_fragment("quoi").has_value());
  CHECK_EQ(std::string(p.title()), std::string(""));
}

TEST(web_page_html_link_at_resolves_a_relative_href_against_the_base) {
  const std::string src = "<body><p><a href=\"voisin.html\">suivre</a></p></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/dossier/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);

  uint16_t x = 0, y = 0;
  REQUIRE(cellule_du_mot(p, 60, 10, "suivre", x, y));
  const std::optional<Url> u = p.link_at(x, y, 0);
  REQUIRE(u.has_value());
  // RÉSOLUE ICI, PAS CHEZ L'APPELANT : la base est Document::base_url(),
  // et RendererCore ne tient que l'URL DEMANDÉE.
  CHECK_EQ(u->serialize(), std::string("file:///var/tmp/dossier/voisin.html"));
}

TEST(web_page_html_link_at_climbs_to_the_anchor_from_a_nested_element) {
  // C'EST CE QUI REND CLIQUABLE LE <strong> À L'INTÉRIEUR D'UN <a>. Sans
  // la remontée par Document::parent(), la moitié des liens réels d'une
  // page seraient morts sur leur partie en gras.
  const std::string src =
      "<body><p><a href=\"cible.html\">avant <strong>GRAS</strong> apres</a></p></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);

  uint16_t x = 0, y = 0;
  REQUIRE(cellule_du_mot(p, 60, 10, "GRAS", x, y));
  const std::optional<Url> u = p.link_at(x, y, 0);
  REQUIRE(u.has_value());
  CHECK_EQ(u->serialize(), std::string("file:///var/tmp/cible.html"));
}

TEST(web_page_html_link_at_answers_nothing_off_a_link) {
  const std::string src =
      "<body><p>ordinaire</p><p><a href=\"c.html\">lien</a></p></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);
  uint16_t x = 0, y = 0;
  REQUIRE(cellule_du_mot(p, 60, 10, "ordinaire", x, y));
  CHECK(!p.link_at(x, y, 0).has_value());
  // Et une cellule sans aucun nœud (au-delà de la fin de la rangée).
  CHECK(!p.link_at(58, y, 0).has_value());
}

TEST(web_page_html_link_at_uses_the_scroll_the_way_paint_does) {
  // MÊME uint32_t scroll QUE paint() ET source_at(), ET POUR LA MÊME
  // RAISON : un uint16_t reproduirait le rebouclage silencieux au-delà de
  // la rangée 65 535 que la revue finale du J1 a corrigé.
  std::string src = "<body>";
  for (int i = 0; i < 200; ++i) src += "<p>bourrage</p>";
  src += "<p><a href=\"c.html\">final</a></p></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);
  REQUIRE(p.height() > 20);

  // On défile jusqu'à voir « final », puis on clique dessus DANS LA
  // FENÊTRE : c'est link_at() qui rajoute scroll, pas l'appelant.
  const uint32_t defile = p.height() - 5;
  Grid g;
  g.cols = 60;
  g.rows = 5;
  p.paint(g, defile, 5);
  bool trouve = false;
  for (uint16_t y = 0; y < 5 && !trouve; ++y) {
    const std::string t = row_text(g, y);
    const size_t i = t.find("final");
    if (i == std::string::npos) continue;
    trouve = true;
    const std::optional<Url> u = p.link_at(static_cast<uint16_t>(i), y, defile);
    REQUIRE(u.has_value());
    CHECK_EQ(u->serialize(), std::string("file:///var/tmp/c.html"));
  }
  CHECK(trouve);
}

TEST(web_page_html_row_of_fragment_finds_the_element_and_says_no_otherwise) {
  std::string src = "<body><p>haut</p>";
  for (int i = 0; i < 40; ++i) src += "<p>remplissage</p>";
  src += "<p id=\"bas\">arrivee</p></body>";
  HtmlPage p(src, "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);

  const std::optional<uint32_t> y = p.row_of_fragment("bas");
  REQUIRE(y.has_value());
  CHECK(*y > 0);
  // La rangée trouvée porte bien le texte visé.
  Grid g;
  g.cols = 60;
  g.rows = 3;
  p.paint(g, *y, 3);
  CHECK(row_text(g, 0).find("arrivee") != std::string::npos);

  // INTROUVABLE : nullopt, jamais une valeur plausible. C'est l'appelant
  // qui décide que ça veut dire scroll = 0 (§13).
  CHECK(!p.row_of_fragment("inexistant").has_value());
}

TEST(web_page_html_title_is_the_real_one) {
  HtmlPage p("<html><head><title>Le vrai titre</title></head><body><p>x</p></body></html>",
             "", base_fichier("/var/tmp/index.html"));
  Interrupt in;
  CHECK(p.layout(60, in) == Halt::Done);
  CHECK_EQ(std::string(p.title()), std::string("Le vrai titre"));
  // ET LE CONTENU DE <title> N'EST PAS PEINT (§10.3) : il est tokenisé en
  // RCDATA, il vit dans le head, et rebuild() part de body().
  Grid g;
  g.cols = 60;
  g.rows = 10;
  p.paint(g, 0, 10);
  for (uint16_t y = 0; y < 10; ++y) {
    CHECK(row_text(g, y).find("Le vrai titre") == std::string::npos);
  }
}
```

```cpp
// tests/test_web_renderer.cpp -- ajouts

namespace {

// Dépose une fixture sur le disque. /var/tmp, JAMAIS /tmp : c'est un tmpfs
// de 2,7 Go qu'une compilation d'essai a déjà rempli.
std::string depose(std::string_view nom, std::string_view contenu) {
  const std::string chemin = "/var/tmp/termos_j2_" + std::string(nom);
  const int fd = ::open(chemin.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
  if (fd >= 0) {
    const ssize_t n = ::write(fd, contenu.data(), contenu.size());
    (void)n;
    ::close(fd);
  }
  return "file://" + chemin;
}

const TabState* onglet(const RendererCore& core, TabId t) {
  const auto it = core.tabs_for_tests().find(t);
  return it == core.tabs_for_tests().end() ? nullptr : &it->second;
}

const Status* first_status(const std::vector<FromEngine>& v) {
  for (const auto& m : v) {
    if (const Status* s = std::get_if<Status>(&m)) return s;
  }
  return nullptr;
}

}  // namespace

TEST(web_renderer_a_click_on_a_link_navigates_to_it) {
  // LE CHEMIN COMPLET, ENTIÈREMENT EXPRIMABLE AVEC L'EXISTANT :
  // MouseIn{Press} -> Page::link_at() -> Loader::start(). Pas un octet de
  // protocole en plus. La branche Press n'existait PAS au J1 --
  // renderer.cpp:365-391 ne traitait que la molette.
  const std::string cible = depose("cible.html", "<body><p>ARRIVEE</p></body>");
  (void)cible;
  const std::string depart =
      depose("depart.html", "<body><p><a href=\"termos_j2_cible.html\">SUIVRE</a></p></body>");

  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 10}}, ToEngine{Navigate{0, depart}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);

  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g1->rows && !trouve; ++y) {
    const size_t i = row_text(*g1, y).find("SUIVRE");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);
  bool arrive = false;
  for (uint16_t y = 0; y < g2->rows; ++y) {
    if (row_text(*g2, y).find("ARRIVEE") != std::string::npos) arrive = true;
  }
  CHECK(arrive);
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK(st->url.find("cible.html") != std::string::npos);
}

TEST(web_renderer_a_click_that_hits_no_link_does_nothing_at_all) {
  const std::string url = depose("simple.html", "<body><p>rien du tout</p></body>");
  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 10}}, ToEngine{Navigate{0, url}},
  }));
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  const Page* avant = st->page.get();
  const std::string url_avant = st->url;

  (void)core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, 2, 0, 0}}}));
  const TabState* apres = onglet(core, 0);
  REQUIRE(apres != nullptr);
  CHECK(apres->page.get() == avant);
  CHECK_EQ(apres->url, url_avant);
  CHECK(!apres->pending_request.has_value());
}

TEST(web_renderer_a_fragment_link_scrolls_without_reloading_anything) {
  // ⚠️ SANS CETTE RÈGLE, chaque <a href="#haut"> d'une table des matières
  // relance un Loader::start(), remet st.scroll à zéro dans
  // apply_response() AVANT que le fragment ne soit appliqué, et
  // reconstruit tout l'arbre -- un aller-retour complet pour un
  // déplacement de curseur.
  std::string html = "<body><p><a href=\"#bas\">DESCENDRE</a></p>";
  for (int i = 0; i < 40; ++i) html += "<p>remplissage</p>";
  html += "<p id=\"bas\">TOUT EN BAS</p></body>";
  const std::string url = depose("ancres.html", html);

  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 8}}, ToEngine{Navigate{0, url}},
  }));
  const Grid* g1 = first_grid(decode_back(a));
  REQUIRE(g1 != nullptr);
  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g1->rows && !trouve; ++y) {
    const size_t i = row_text(*g1, y).find("DESCENDRE");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);

  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  const Page* page_avant = st->page.get();
  CHECK_EQ(st->scroll, uint32_t(0));

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));

  const TabState* apres = onglet(core, 0);
  REQUIRE(apres != nullptr);
  // LA MÊME PAGE, LE MÊME OBJET : rien n'a été rechargé ni rebâti.
  CHECK(apres->page.get() == page_avant);
  CHECK(!apres->pending_request.has_value());
  CHECK(apres->scroll > 0);
  CHECK(apres->url.find("#bas") != std::string::npos);
  // ET L'HISTORIQUE A BIEN AVANCÉ : un fragment est une entrée.
  CHECK_EQ(apres->back.size(), size_t(1));

  const Grid* g2 = first_grid(decode_back(b));
  REQUIRE(g2 != nullptr);
  bool en_bas = false;
  for (uint16_t y = 0; y < g2->rows; ++y) {
    if (row_text(*g2, y).find("TOUT EN BAS") != std::string::npos) en_bas = true;
  }
  CHECK(en_bas);
}

TEST(web_renderer_opening_a_url_with_a_fragment_paints_another_window) {
  // « OUVRIR #s PEINT UNE AUTRE FENÊTRE QU'OUVRIR SANS » : la propriété
  // observable d'un seul geste (§12.2).
  std::string html = "<body><p>PREMIERE LIGNE</p>";
  for (int i = 0; i < 40; ++i) html += "<p>remplissage</p>";
  html += "<p id=\"fin\">DERNIERE LIGNE</p></body>";
  const std::string url = depose("frag.html", html);

  RendererCore sans;
  const auto a = decode_back(sans.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, url}},
  })));
  RendererCore avec;
  const auto b = decode_back(avec.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, url + "#fin"}},
  })));
  const Grid* ga = first_grid(a);
  const Grid* gb = first_grid(b);
  REQUIRE(ga != nullptr);
  REQUIRE(gb != nullptr);
  CHECK(row_text(*ga, 0) != row_text(*gb, 0));
  CHECK(row_text(*ga, 0).find("PREMIERE LIGNE") != std::string::npos);

  const TabState* st = onglet(avec, 0);
  REQUIRE(st != nullptr);
  CHECK(st->scroll > 0);
  // ET LE FRAGMENT EST CONSOMMÉ : il ne se réapplique pas au prochain
  // redimensionnement, ce qui annulerait tout défilement de l'utilisateur.
  CHECK(!st->pending_fragment.has_value());
}

TEST(web_renderer_an_unknown_fragment_shows_the_top_never_a_blank_page) {
  const std::string url = depose("court.html", "<body><p>SEULE LIGNE</p></body>");
  RendererCore core;
  const auto msgs = decode_back(core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}},
      ToEngine{Navigate{0, url + "#personne"}},
  })));
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 0).find("SEULE LIGNE") != std::string::npos);
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK_EQ(st->scroll, uint32_t(0));
}

TEST(web_renderer_going_back_returns_to_the_previous_page) {
  const std::string un = depose("hist1.html", "<body><p>PAGE UNE</p></body>");
  const std::string deux = depose("hist2.html", "<body><p>PAGE DEUX</p></body>");
  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, un}},
  }));
  (void)core.feed(request_bytes({ToEngine{Navigate{0, deux}}}));
  {
    const TabState* st = onglet(core, 0);
    REQUIRE(st != nullptr);
    CHECK_EQ(st->back.size(), size_t(1));
    CHECK_EQ(st->forward.size(), size_t(0));
  }

  const auto msgs = decode_back(core.feed(request_bytes({ToEngine{HistoryBack{0}}})));
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  bool revenu = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    if (row_text(*g, y).find("PAGE UNE") != std::string::npos) revenu = true;
  }
  CHECK(revenu);
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK_EQ(st->back.size(), size_t(0));
  CHECK_EQ(st->forward.size(), size_t(1));
  CHECK(st->url.find("hist1.html") != std::string::npos);
}

TEST(web_renderer_going_back_then_forward_returns_where_it_was) {
  const std::string un = depose("aller1.html", "<body><p>PAGE UNE</p></body>");
  const std::string deux = depose("aller2.html", "<body><p>PAGE DEUX</p></body>");
  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, un}},
  }));
  (void)core.feed(request_bytes({ToEngine{Navigate{0, deux}}}));
  (void)core.feed(request_bytes({ToEngine{HistoryBack{0}}}));
  const auto msgs = decode_back(core.feed(request_bytes({ToEngine{HistoryForward{0}}})));
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  bool revenu = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    if (row_text(*g, y).find("PAGE DEUX") != std::string::npos) revenu = true;
  }
  CHECK(revenu);
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK_EQ(st->back.size(), size_t(1));
  CHECK_EQ(st->forward.size(), size_t(0));
}

TEST(web_renderer_a_new_navigation_forgets_the_forward_stack) {
  // LE COMPORTEMENT DE TOUS LES NAVIGATEURS, et la seule règle qui empêche
  // « avancer » de mener quelque part que l'utilisateur n'a jamais visité
  // depuis cette page-ci.
  const std::string un = depose("f1.html", "<body><p>UN</p></body>");
  const std::string deux = depose("f2.html", "<body><p>DEUX</p></body>");
  const std::string trois = depose("f3.html", "<body><p>TROIS</p></body>");
  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, un}},
  }));
  (void)core.feed(request_bytes({ToEngine{Navigate{0, deux}}}));
  (void)core.feed(request_bytes({ToEngine{HistoryBack{0}}}));
  CHECK_EQ(onglet(core, 0)->forward.size(), size_t(1));
  (void)core.feed(request_bytes({ToEngine{Navigate{0, trois}}}));
  CHECK_EQ(onglet(core, 0)->forward.size(), size_t(0));
}

TEST(web_renderer_history_on_an_empty_stack_is_ignored_and_opens_no_tab) {
  // §13 : IGNORÉ, le bouton reste dessiné -- l'App n'a pas d'état grisé au
  // J2. Et MÊME GARDE QUE LA BRANCHE Credit : un message pour un onglet
  // jamais ouvert ne doit pas le créer.
  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}},
      ToEngine{Navigate{0, "data:text/html,<p>seule</p>"}},
  }));
  (void)core.feed(request_bytes({ToEngine{HistoryBack{0}}, ToEngine{HistoryForward{0}}}));
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK(st->page != nullptr);
  CHECK_EQ(st->back.size(), size_t(0));
  CHECK_EQ(st->forward.size(), size_t(0));

  (void)core.feed(request_bytes({ToEngine{HistoryBack{9}}}));
  CHECK(onglet(core, 9) == nullptr);
}

TEST(web_renderer_reports_the_document_title_instead_of_the_constant) {
  const std::string url = depose(
      "titre.html", "<html><head><title>Le titre reel</title></head>"
                    "<body><p>corps</p></body></html>");
  RendererCore core;
  const auto msgs = decode_back(core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, url}},
  })));
  bool vu = false;
  for (const auto& m : msgs) {
    if (const Status* s = std::get_if<Status>(&m)) {
      if (s->title == "Le titre reel") vu = true;
    }
  }
  CHECK(vu);
}

TEST(web_renderer_falls_back_to_the_constant_when_a_page_has_no_title) {
  RendererCore core;
  const auto msgs = decode_back(core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}},
      ToEngine{Navigate{0, "data:text/plain,juste du texte"}},
  })));
  const Status* s = first_status(msgs);
  REQUIRE(s != nullptr);
  CHECK_EQ(s->title, std::string("Navigateur"));
}

TEST(web_renderer_clamps_a_monstrous_title_instead_of_killing_the_daemon) {
  // ⚠️ CE CAS N'EST PAS DE L'HYGIÈNE, C'EST UNE FRONTIÈRE DE CONFIANCE :
  // FromEngineDecoder REFUSE un titre au-delà de kMaxTitleBytes et pose
  // frames_.fail() -- DANS LE DÉMON. Une page hostile de 1 Mio de <title>
  // ferait donc conclure au démon que « ce processus n'est pas celui que
  // j'ai lancé ». Le moteur TRONQUE, sur une frontière UTF-8.
  std::string titre;
  while (titre.size() < 3u * kMaxTitleBytes) titre += "éé";   // deux octets par « é »
  const std::string url =
      depose("gros_titre.html", "<html><head><title>" + titre + "</title></head>"
                                "<body><p>x</p></body></html>");
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, url}},
  }));
  FromEngineDecoder d;
  d.feed(sortie);
  while (d.next()) { /* tout consommer */ }
  CHECK(!d.failed());

  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  REQUIRE(st->last_status.has_value());
  CHECK(st->last_status->title.size() <= kMaxTitleBytes);
  // TRONQUÉ SUR UNE FRONTIÈRE UTF-8 : jamais un demi « é », qui
  // deviendrait U+FFFD dans la barre d'état du bureau.
  CHECK(st->last_status->title.size() % 2 == 0);
}

TEST(web_renderer_refuses_a_link_whose_resolved_url_is_absurdly_long) {
  // MÊME FRONTIÈRE, AUTRE CHAMP : Status::url est borné par kMaxUrlBytes
  // côté démon. Une URL FABRIQUÉE DANS LE MOTEUR (par résolution d'un
  // href) n'a traversé aucun décodeur : c'est ici qu'elle est bornée.
  std::string long_nom(kMaxUrlBytes + 1024, 'a');
  const std::string url =
      depose("long.html", "<body><p><a href=\"" + long_nom + "\">CLIC</a></p></body>");
  RendererCore core;
  const auto msgs = decode_back(core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, url}},
  })));
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g->rows && !trouve; ++y) {
    const size_t i = row_text(*g, y).find("CLIC");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));
  FromEngineDecoder d;
  d.feed(b);
  while (d.next()) { /* tout consommer */ }
  CHECK(!d.failed());
  // NOMMÉE, JAMAIS AVALÉE : la page le DIT, exactement comme la branche
  // Navigate du J1 (renderer.cpp:305).
  const Grid* g2 = first_grid(decode_back(b));
  REQUIRE(g2 != nullptr);
  bool dit = false;
  for (uint16_t y = 0; y < g2->rows; ++y) {
    if (row_text(*g2, y).find("URL invalide") != std::string::npos) dit = true;
  }
  CHECK(dit);
}
```

```cpp
// tests/test_browser.cpp -- ajouts. LES TROIS SITES MORTS.

TEST(browser_alt_arrows_send_the_two_history_messages) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  (void)m.received();

  KeyEvent gauche;
  gauche.key = Key::Left;
  gauche.mods = mod::Alt;
  app.on_key(gauche);
  KeyEvent droite;
  droite.key = Key::Right;
  droite.mods = mod::Alt;
  app.on_key(droite);

  const auto vus = m.received();
  CHECK_EQ(count_of<web::HistoryBack>(vus), 1);
  CHECK_EQ(count_of<web::HistoryForward>(vus), 1);
  // ET LE GESTE RESTE AVALÉ, jamais transmis comme une simple flèche : la
  // page ne doit pas voir passer un Alt+gauche.
  CHECK_EQ(count_of<web::KeyIn>(vus), 0);
}

TEST(browser_the_urlbar_back_and_forward_buttons_are_no_longer_dead) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  Surface s(80, 24);
  app.render(s.root());
  (void)m.received();

  // Les rectangles réellement peints, jamais des coordonnées devinées :
  // hit() répond d'après ce qui a été dessiné.
  for (int x = 0; x < 80; ++x) {
    if (app.urlbar_for_tests().hit(x, 0) == UrlBar::Hit::Back) {
      app.on_mouse(MouseEvent{MouseAction::Press, 0, x, 0, 0});
      break;
    }
  }
  for (int x = 0; x < 80; ++x) {
    if (app.urlbar_for_tests().hit(x, 0) == UrlBar::Hit::Forward) {
      app.on_mouse(MouseEvent{MouseAction::Press, 0, x, 0, 0});
      break;
    }
  }
  const auto vus = m.received();
  CHECK_EQ(count_of<web::HistoryBack>(vus), 1);
  CHECK_EQ(count_of<web::HistoryForward>(vus), 1);
}

TEST(browser_the_context_menu_back_entry_is_no_longer_dead) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  (void)m.received();
  app.run_context_menu_for_tests(WebApp::ContextMenuItem::Cmd::Back);
  app.run_context_menu_for_tests(WebApp::ContextMenuItem::Cmd::Forward);
  const auto vus = m.received();
  CHECK_EQ(count_of<web::HistoryBack>(vus), 1);
  CHECK_EQ(count_of<web::HistoryForward>(vus), 1);
}

TEST(browser_shows_the_page_title_instead_of_the_constant) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  CHECK_EQ(host.title, std::string("Navigateur"));

  web::Status s;
  s.tab = 0;
  s.title = "Un titre de page";
  s.url = "file:///var/tmp/x.html";
  m.send(web::FromEngine{s});
  app.on_readable();

  CHECK_EQ(host.title, std::string("Un titre de page"));
  Surface surf(80, 24);
  app.render(surf.root());
  bool vu = false;
  for (int y = 0; y < 24; ++y) {
    if (surf.text_row(y).find("Un titre de page") != std::string::npos) vu = true;
  }
  CHECK(vu);
}
```

⚠️ **Deux accesseurs de test sont nécessaires côté App et n'existent pas** :
`WebApp::urlbar_for_tests()` (rendant `const UrlBar&`) et
`WebApp::run_context_menu_for_tests(ContextMenuItem::Cmd)`. Les deux portent le suffixe
**parce que la convention du dépôt est massive** (une trentaine d'occurrences distinctes) et
que le second passage de `balayage.py` signale une API `_for_tests` que plus aucun test
n'appelle — un accesseur nu échapperait aux **deux** passages. `run_context_menu()` est déjà
privée et non testable autrement : sans l'accesseur, l'entrée de menu resterait morte
**et sans cas**, ce qui est exactement l'état d'avant cette tâche.

- [ ] **Étape 2 : le lancer et constater l'échec**

Lancer :
```bash
cmake --build build-release -j"$(nproc)" \
  && ./build-release/termos_tests web_wire_ && ./build-release/termos_tests web_page_ \
  && ./build-release/termos_tests web_renderer_ && ./build-release/termos_tests browser_
```

Attendu : **ÉCHEC de compilation**, et il est nommé par le compilateur parce que les deux
`std::visit` du dépôt sont **exhaustifs sans `default` ni `auto&&`** :
« `error: no matching function for call to 'sshos::overloaded<...>::operator()(const
sshos::web::HistoryBack&)'` » dans `wire.cpp` **et** dans `renderer.cpp`. Ajouter un message
sans le traiter aux deux endroits **ne compile pas** — c'est le garde, et il est gratuit.
Puis « `error: 'class sshos::web::Page' has no member named 'link_at'` », et une fois les
virtuelles déclarées « `error: invalid new-expression of abstract class type
'sshos::web::PlainTextPage'` » tant que les trois replis manquent.

Une fois tout déclaré et réduit à des corps vides, l'échec devient :
« `FAIL web_renderer_a_click_on_a_link_navigates_to_it  CHECK(arrive)` »,
« `FAIL web_renderer_reports_the_document_title_instead_of_the_constant  CHECK(vu)` », et
« `FAIL browser_alt_arrows_send_the_two_history_messages  CHECK_EQ(count_of<web::HistoryBack>(vus), 1)
obtenu = 0  attendu = 1` ».

- [ ] **Étape 3 : l'implémentation minimale**

```cpp
// src/web/engine/page.hpp -- Page gagne trois virtuelles. Le fichier gagne
// #include "web/url/url.hpp" : web/engine -> web/url est une arête
// AUTORISÉE, et Url était déjà dans le vocabulaire de RendererCore.

  // L'URL DU LIEN SOUS CETTE CELLULE, DÉJÀ RÉSOLUE contre la base du
  // document, ou nullopt. PlainTextPage rend toujours nullopt.
  //
  // ⚠️ RÉSOLUE ICI, ET PAS CHEZ L'APPELANT : la base est
  // Document::base_url(), et RendererCore ne voit pas le DOM -- il ne
  // tient que TabState::current_url, qui est l'URL DEMANDÉE. Les deux sont
  // égales au J2 (aucune redirection) et DIVERGENT au J5a, où la base doit
  // être l'URL FINALE. Résoudre chez l'appelant marcherait aujourd'hui et
  // obligerait à corriger CHAQUE site de résolution le jour où les
  // redirections arrivent.
  //
  // ⚠️ MÊME `uint32_t scroll` QUE paint() ET source_at(), ET POUR LA MÊME
  // RAISON : un uint16_t y aurait reproduit le rebouclage silencieux
  // au-delà de la rangée 65 535 corrigé à la revue finale du J1.
  [[nodiscard]] virtual std::optional<Url> link_at(uint16_t x, uint16_t y,
                                                   uint32_t scroll) const = 0;

  // LA RANGÉE OÙ COMMENCE L'ÉLÉMENT D'IDENTIFIANT `id`, ou nullopt.
  // PlainTextPage rend toujours nullopt.
  //
  // ⚠️ VIRTUELLE, ET C'EST LA RÈGLE DE COUCHES QUI LE DÉCIDE : la chaîne
  // element_by_id() -> span() -> première rangée de la liste traverse le
  // DOM, que RendererCore ne voit pas. La faire chez l'appelant exigerait
  // un dynamic_cast<HtmlPage*> en production -- une seconde porte.
  //
  // ⚠️ N'A DE SENS QU'APRÈS layout() : la correspondance décalage ->
  // rangée n'existe pas tant que la liste d'affichage n'est pas bâtie.
  // C'est pourquoi l'appelant l'invoque APRÈS la passe de mise en page, et
  // seulement sur Halt::Done.
  [[nodiscard]] virtual std::optional<uint32_t> row_of_fragment(std::string_view id) const = 0;

  // LE TITRE DU DOCUMENT, ou une vue VIDE. PlainTextPage rend toujours
  // vide -- un fichier texte n'a pas de titre, et en inventer un depuis le
  // nom de fichier serait une devinette affichée comme un fait.
  //
  // ⚠️ LA VUE EST VALIDE JUSQU'À LA PROCHAINE MUTATION DU DOCUMENT.
  // L'appelant (renderer.cpp) en fait une std::string immédiatement, parce
  // qu'il la borne et la range dans Status.
  [[nodiscard]] virtual std::string_view title() const = 0;
```

```cpp
// src/web/engine/page.cpp -- les trois replis de PlainTextPage.
std::optional<Url> PlainTextPage::link_at(uint16_t, uint16_t, uint32_t) const { return std::nullopt; }
std::optional<uint32_t> PlainTextPage::row_of_fragment(std::string_view) const { return std::nullopt; }
std::string_view PlainTextPage::title() const { return {}; }
```

```cpp
// src/web/engine/html_page.cpp

std::optional<Url> HtmlPage::link_at(uint16_t x, uint16_t y, uint32_t scroll) const {
  const dom::NodeId touche = list_.node_at(x, scroll + static_cast<uint32_t>(y));
  // ⚠️ ON REMONTE PAR Document::parent() JUSQU'AU PREMIER ANCÊTRE PORTANT
  // UN href : c'est ce qui rend cliquable le <strong> à l'intérieur d'un
  // <a>. Sans la remontée, la moitié des liens réels seraient morts sur
  // leur partie en gras.
  //
  // ⚠️ ET C'EST doc_.attr() DIRECTEMENT, JAMAIS DomHost::get_property() :
  // ce gestionnaire est du C++, passer par le pont serait de la
  // CÉRÉMONIE, et un appelant de cérémonie ne prouve rien (§9 bis de
  // REPRISE.md, défaut n° 10).
  for (dom::NodeId n = touche; n.valid();) {
    if (const std::optional<std::string_view> href = doc_.attr(n, "href")) {
      return parse_url(*href, &doc_.base_url());
    }
    const std::optional<dom::NodeId> p = doc_.parent(n);
    if (!p) break;
    n = *p;
  }
  return std::nullopt;
}

std::optional<uint32_t> HtmlPage::row_of_fragment(std::string_view id) const {
  const dom::NodeId cible = doc_.element_by_id(id);
  if (!cible.valid()) return std::nullopt;
  const std::optional<dom::SourceSpan> sp = doc_.span(cible);
  if (!sp) return std::nullopt;
  // UNE PASSE SUR LA LISTE, DANS L'ORDRE DU DOCUMENT : la première rangée
  // dont un décalage source atteint celui de l'élément.
  //
  // ⚠️ PAS D'Interrupt ICI, ET C'EST BORNÉ : ce parcours coûte UNE passe
  // sur la liste d'affichage, elle-même bornée par Loader::kMaxFileBytes,
  // et il tourne UNE FOIS PAR NAVIGATION -- jamais par trame. Le mettre
  // sous Interrupt exigerait de le rendre reprenable, donc un second état
  // dans HtmlPage, pour un coût qu'aucune trame ne paie.
  for (uint32_t y = 0; y < list_.height(); ++y) {
    for (const paint::Segment& s : list_.row(y).segments) {
      for (const size_t off : s.col_source) {
        if (off >= sp->begin) return y;
      }
    }
  }
  return std::nullopt;
}

std::string_view HtmlPage::title() const { return doc_.title(); }
```

```cpp
// src/web/wire/wire.hpp
struct HistoryBack    { TabId tab = 0; };
struct HistoryForward { TabId tab = 0; };
using ToEngine = std::variant<Open, Close, Navigate, Viewport, KeyIn, MouseIn,
                              Credit, Stop, HistoryBack, HistoryForward>;

// src/web/wire/wire.cpp -- deux tags, deux lambdas d'encodage, deux cas de
// décodage, sur le MODÈLE EXACT d'Open/Close/Stop (u32 nu, rien d'autre).
enum class ToTag : uint8_t {
  Open = 1, Close = 2, Navigate = 3, Viewport = 4,
  KeyIn = 5, MouseIn = 6, Credit = 7, Stop = 8,
  HistoryBack = 9, HistoryForward = 10,
};
// … dans encode(const ToEngine&) :
[&](const HistoryBack& x) { tag = static_cast<uint8_t>(ToTag::HistoryBack); w.u32(x.tab); },
[&](const HistoryForward& x) { tag = static_cast<uint8_t>(ToTag::HistoryForward); w.u32(x.tab); },
// … dans ToEngineDecoder::next() :
case ToTag::HistoryBack:    { HistoryBack x;    x.tab = r.u32(); out = ToEngine{x}; break; }
case ToTag::HistoryForward: { HistoryForward x; x.tab = r.u32(); out = ToEngine{x}; break; }
```

```cpp
// src/web/renderer/renderer.cpp -- dans le namespace anonyme, à côté de
// clamp_scroll() et scroll_by().

// VRAI si `a` et `b` désignent le MÊME document et ne diffèrent que par
// leur fragment. Écrite champ par champ : Url n'a pas d'operator==, et lui
// en donner un serait une surface publique pour un besoin qui n'existe
// qu'ici (même argument que same_status(), ronde de correction 1, T4-R2).
bool same_document(const Url& a, const Url& b) {
  return a.scheme == b.scheme && a.username == b.username && a.password == b.password &&
         a.host == b.host && a.port == b.port && a.path == b.path && a.query == b.query &&
         a.has_host == b.has_host && a.has_query == b.has_query;
}

// TRONQUE À kMaxTitleBytes SUR UNE FRONTIÈRE UTF-8.
// ⚠️ CE N'EST PAS DE L'HYGIÈNE : FromEngineDecoder REFUSE un titre plus
// long et pose frames_.fail() -- DANS LE DÉMON, qui en conclut que « ce
// processus n'est pas celui que j'ai lancé ». Une page hostile de 1 Mio de
// <title> tuerait donc le moteur. Et la frontière UTF-8 compte : un demi
// « é » deviendrait U+FFFD dans la barre d'état du bureau.
std::string clamp_title(std::string_view t) {
  if (t.size() <= kMaxTitleBytes) return std::string(t);
  size_t n = kMaxTitleBytes;
  while (n > 0 && (static_cast<unsigned char>(t[n]) & 0xC0) == 0x80) --n;
  return std::string(t.substr(0, n));
}

// LANCE UN CHARGEMENT VERS `dest` SANS TOUCHER AUX PILES D'HISTORIQUE :
// celles-ci sont la responsabilité de l'APPELANT, et c'est ce qui permet à
// HistoryBack d'emprunter exactement le même chemin que Navigate sans
// qu'un « reculer » ne s'empile lui-même -- le rond classique.
// `affiche` est ce que la barre d'URL montrera : la chaîne TAPÉE pour un
// Navigate (inchangé depuis le J1), la forme sérialisée pour un lien ou un
// retour, qui n'ont pas de chaîne tapée.
void start_load(TabState& st, Loader& loader, Interrupt& in, const Url& dest,
                std::string affiche) {
  if (st.pending_request) {
    loader.cancel(*st.pending_request);
    st.pending_request.reset();
  }
  in.reset();
  st.current_url = dest;
  st.url = std::move(affiche);
  st.pending_request = loader.start(Request{dest});
  st.dirty = true;
}

// APPLIQUE UN FRAGMENT SUR UNE PAGE DÉJÀ MISE EN PAGE.
// §13 : introuvable -> scroll = 0, JAMAIS une page vide.
void apply_fragment(TabState& st, std::string_view id) {
  const std::optional<uint32_t> y = st.page ? st.page->row_of_fragment(id) : std::nullopt;
  st.scroll = y.value_or(0);
  clamp_scroll(st);
}

// L'ACTIVATION D'UN LIEN. Elle SEULE porte la règle du fragment.
void activate_link(TabState& st, Loader& loader, Interrupt& in, const Url& dest) {
  const std::string serialisee = dest.serialize();
  // MÊME FRONTIÈRE QUE clamp_title(), AUTRE CHAMP : cette URL a été
  // FABRIQUÉE DANS LE MOTEUR par résolution d'un href, elle n'a traversé
  // aucun décodeur. Nommée, jamais avalée -- exactement comme la branche
  // Navigate du J1.
  if (serialisee.size() > kMaxUrlBytes) {
    st.page = std::make_unique<PlainTextPage>("URL invalide : lien trop long");
    st.scroll = 0;
    st.needs_layout = true;
    st.dirty = true;
    return;
  }
  if (st.current_url) st.back.push_back(*st.current_url);
  st.forward.clear();

  // ⚠️ LA RÈGLE DU FRAGMENT NE VIT QUE SUR CE CHEMIN, ET PAS SUR CELUI DE
  // `Navigate`. reload_page() (apps/browser/browser.cpp:190) envoie un
  // Navigate avec la MÊME chaîne url_ : une règle « même document -> ne
  // recharge pas » posée là casserait [Recharger] et F5 dès que l'URL
  // courante porte un fragment. Un Navigate recharge donc TOUJOURS, et le
  // fragment s'applique après le chargement, par st.pending_fragment.
  if (st.current_url && st.page && same_document(*st.current_url, dest)) {
    st.current_url = dest;
    st.url = serialisee;
    apply_fragment(st, dest.has_fragment ? std::string_view(dest.fragment) : std::string_view());
    st.dirty = true;
    return;
  }
  start_load(st, loader, in, dest, serialisee);
}
```

```cpp
// src/web/renderer/renderer.cpp -- apply_response() : le fragment est ARMÉ
// ici, appliqué après la mise en page.
void apply_response(std::map<TabId, TabState>& tabs, const Response& resp) {
  for (auto& [tab, st] : tabs) {
    if (!st.pending_request || *st.pending_request != resp.id) continue;
    (void)tab;
    st.pending_request.reset();
    const Url base = st.current_url.value_or(Url{});
    st.page = resp.ok ? make_page(resp, base)
                      : std::make_unique<PlainTextPage>("Erreur : " + resp.error);
    st.scroll = 0;
    // ⚠️ ARMÉ, PAS APPLIQUÉ : la correspondance décalage -> rangée n'existe
    // pas encore, la page n'a pas été mise en page. L'appliquer ici
    // donnerait toujours zéro.
    st.pending_fragment.reset();
    if (st.current_url && st.current_url->has_fragment) {
      st.pending_fragment = st.current_url->fragment;
    }
    st.needs_layout = true;
    return;
  }
}
```

```cpp
// src/web/renderer/renderer.cpp -- la branche MouseIn gagne Press, la
// branche Navigate gagne l'historique, run() gagne deux visiteurs et le
// fragment d'après mise en page, et Status gagne le vrai titre.

// … dans la branche Navigate. LA COPIE EST PRISE AVANT L'AFFECTATION, et
// elle est NOMMÉE : sans elle, la lecture du bloc dépendrait de l'ordre de
// deux lignes voisines, ce qui est exactement comment un empilement finit
// par pousser l'URL d'ARRIVÉE au lieu de celle de DÉPART.
                       const std::optional<Url> avant_ce_saut = st.current_url;
                       st.current_url = *parsed;
                       if (avant_ce_saut) st.back.push_back(*avant_ce_saut);
                       // UNE NAVIGATION NEUVE OUBLIE « AVANCER » : sans ça,
                       // le bouton mènerait quelque part que l'utilisateur
                       // n'a jamais visité DEPUIS cette page-ci.
                       st.forward.clear();
                       st.pending_request = loader_.start(Request{*parsed});

// … dans la branche MouseIn, après le bloc molette :
                       // MÊME GARDE-FOU QUE Key::PgUp/PgDn et
                       // WheelUp/WheelDown (ruling T9bis-R3) : `m.action`
                       // traverse le fil en uint8_t NU. Épinglée en VALEUR
                       // ABSOLUE : `Press == 0` aujourd'hui, et une
                       // insertion en tête de MouseAction ferait répondre
                       // ce clic au mauvais geste, silencieusement.
                       static_assert(static_cast<uint8_t>(MouseAction::Press) == 0,
                                     "MouseAction::Press a change de valeur numerique : "
                                     "le clic sur un lien du moteur web repondrait "
                                     "au mauvais geste");
                       if (m.action == static_cast<uint8_t>(MouseAction::Press) &&
                           m.button == 0 && st.page) {
                         if (const std::optional<Url> cible =
                                 st.page->link_at(m.x, m.y, st.scroll)) {
                           activate_link(st, loader_, *interrupt_, *cible);
                           st.dirty = true;
                         }
                       }

// … deux visiteurs de plus dans le std::visit exhaustif :
                     [&](const HistoryBack& m) {
                       // MÊME GARDE QUE LA BRANCHE Credit, ET POUR LA MÊME
                       // RAISON : tabs_[m.tab] CRÉERAIT l'onglet. Un
                       // message d'historique pour un onglet jamais ouvert
                       // ne doit rien ouvrir.
                       auto it = tabs_.find(m.tab);
                       if (it == tabs_.end()) return;
                       TabState& st = it->second;
                       // PILE VIDE : IGNORÉ (§13). Le bouton reste
                       // dessiné -- l'App n'a pas d'état grisé au J2.
                       if (st.back.empty()) return;
                       const Url dest = st.back.back();
                       st.back.pop_back();
                       if (st.current_url) st.forward.push_back(*st.current_url);
                       start_load(st, loader_, *interrupt_, dest, dest.serialize());
                     },
                     [&](const HistoryForward& m) {
                       auto it = tabs_.find(m.tab);
                       if (it == tabs_.end()) return;
                       TabState& st = it->second;
                       if (st.forward.empty()) return;
                       const Url dest = st.forward.back();
                       st.forward.pop_back();
                       if (st.current_url) st.back.push_back(*st.current_url);
                       start_load(st, loader_, *interrupt_, dest, dest.serialize());
                     },

// … dans la passe de mise en page, APRÈS clamp_scroll(st) et le
//    `st.needs_layout = (h != Halt::Done)` de la tâche 1 :
        if (h == Halt::Done && st.pending_fragment) {
          // APRÈS LA MISE EN PAGE, ET SEULEMENT SUR Done : sur Stopped la
          // liste d'affichage est PARTIELLE, la rangée trouvée serait
          // fausse, et needs_layout reste vrai -- le tour suivant
          // l'appliquera sur une liste complète.
          apply_fragment(st, *st.pending_fragment);
          // CONSOMMÉ : sans ce reset, chaque redimensionnement de fenêtre
          // ramènerait l'utilisateur à l'ancre, annulant tout défilement.
          st.pending_fragment.reset();
        }

// … le Status, à la place de la constante (renderer.cpp:492) :
      const std::string_view brut = st.page ? st.page->title() : std::string_view();
      const std::string titre = brut.empty() ? std::string("Navigateur") : clamp_title(brut);
      const Status maintenant{tab, st.in_seq, titre, st.url};
```

```cpp
// src/apps/browser/browser.cpp -- LES TROIS SITES MORTS.

// :363, dans on_key()
  if ((k.mods & mod::Alt) != 0 && (k.key == Key::Left || k.key == Key::Right)) {
    // ⚠️ ON NE POSE PAS `loading_ = true` ICI, contrairement à
    // reload_page() : le moteur a le droit d'IGNORER ce message (pile
    // vide, §13) et n'enverra alors aucune grille neuve. Le bouton
    // [Arrêter] resterait affiché pour toujours -- un indicateur collé est
    // pire qu'aucun indicateur.
    send(k.key == Key::Left ? web::ToEngine{web::HistoryBack{kTab}}
                            : web::ToEngine{web::HistoryForward{kTab}});
    return;
  }

// :458-462, dans on_mouse()
      case UrlBar::Hit::Back:
        send(web::ToEngine{web::HistoryBack{kTab}});
        return;
      case UrlBar::Hit::Forward:
        send(web::ToEngine{web::HistoryForward{kTab}});
        return;

// :552-554, dans run_context_menu()
    case ContextMenuItem::Cmd::Back:
      send(web::ToEngine{web::HistoryBack{kTab}});
      return;
    case ContextMenuItem::Cmd::Forward:
      send(web::ToEngine{web::HistoryForward{kTab}});
      return;

// … et dans la branche web::Status de on_readable(), à côté de
// `title_ = s.title;` : LA BARRE DE TITRE DE LA FENÊTRE SUIT LA PAGE.
                       title_ = s.title;
                       if (host_ != nullptr) host_->set_title(title_);
```

```
// src/apps/browser/urlbar.cpp:93 -- la clause tombe, le fait reste.
  // BACK/FORWARD : dessinés « grises » -- l'App n'a AUCUN etat
  // d'historique au J2 (les piles vivent dans le moteur, TabState), donc
  // elle ne sait pas si un retour est possible. L'aspect seul change, pas
  // la cliquabilite (voir browser_urlbar_back_and_forward_are_always_
  // clickable_even_without_history) : WebApp::on_mouse() envoie
  // web::HistoryBack/HistoryForward, et le moteur IGNORE le message sur
  // une pile vide (§13 de la spec du J2).
```

⚠️ **Gardes à discriminer en les RETIRANT réellement**, 10 à 20 exécutions chacune : la
remontée `doc_.parent()` de `link_at()` ; le `same_document()` d'`activate_link()` ; le
`st.forward.clear()` ; le `if (st.back.empty()) return;` ; le `tabs_.find` (contre
`tabs_[m.tab]`) ; le `h == Halt::Done` de l'application du fragment ; le
`st.pending_fragment.reset()` ; `clamp_title()` ; la borne `kMaxUrlBytes`. **Celle qu'aucun
cas ne discrimine se déclare telle dans le rapport de tâche.**

- [ ] **Étape 4 : le relancer et constater le succès**

```bash
cmake --build build-release -j"$(nproc)" \
  && ./build-release/termos_tests web_ && ./build-release/termos_tests browser_
cmake --build build-debug -j"$(nproc)" && ./build-debug/termos_tests web_
python3 tools/couches.py --strict          # apps/browser -> wire + url, jamais le moteur
grep -rn "J7" src/apps/browser/            # ATTENDU : plus une seule mention d'historique
```

- [ ] **Étape 5 : commiter**

```bash
git add src/web/engine src/web/wire src/web/renderer src/apps/browser \
        tests/test_web_wire.cpp tests/test_web_page.cpp tests/test_web_renderer.cpp \
        tests/test_browser.cpp
git commit -m "feat(navigateur): on navigue -- le clic sur un lien, le fragment, l'historique et le vrai titre"
```

---

## Tâche 12 : la campagne, le recompte des treize, la sonde, et le bilan

⚠️ **CETTE TÂCHE MESURE. ELLE NE CITE RIEN.** Le bilan du jalon 1 a divisé une **rafale de
terminal entier** par un **compte de cellules de contenu seul** — deux grandeurs qui ne se
comparent jamais — et a annoncé **1,30×** la référence là où la mesure honnête donne **1,00×**
(7 649 o / 3 600 cellules = 2,125 o/cellule, imputés à un dénominateur qui n'était pas le
sien). `tools/mesure_bande_passante.py` porte depuis le correctif — `bytes_par_rangee()` et
`contenu_seul()`, qui imputent **chaque octet à sa rangée**. **Tout chiffre de ce bilan sort de
ces deux fonctions-là, ou il ne sort pas.**

⚠️ **Et le recompte des treize se fait contre DEUX mesures indépendantes**, jamais contre la
liste du §15.1 seule : `tools/atteignabilite.py` **et** un **retrait connu**. Treize paragraphes
sans filet, c'est exactement l'état qui a caché vingt-quatre défauts, dont celui qui a rendu
`vim` inutilisable avec 732 tests au vert.

**Fichiers :**
- Modifier : `tools/verif_navigateur.py` — une section 4 : un `.html` déposé, un lien suivi, un retour
- Modifier : `tools/mesure_bande_passante.py` — une option `--page <chemin>` pour mesurer **deux** fixtures par le **même** chemin de code
- Créer : `/var/tmp/campagne_j2.py` — copie de `tools/mutation.py` remplie (⚠️ **hors du dépôt**, jamais commitée)
- Modifier : `docs/REPRISE-NAVIGATEUR.md` — le bilan, les pièges du jalon, l'inventaire recompté
- Test : aucun cas neuf ; cette tâche **transforme chaque survivante en cas** dans les fichiers existants

**Interfaces :**
- Consomme : `tools/atteignabilite.py` (`--racine`, `--strict`, tâche 0) · `tools/couches.py`
  (`--racine`, `--strict`, `--essai`) · `tools/balayage.py` (`--racine`, `--strict`) ·
  `tools/mutation.py` (le gabarit : `FILES`, `FILTERS`, `M`, `DRY=1`) · `tools/sonde.py`
  (`spawn`, `clic`, `suivre`, `trouve`, `grid_has`, `montre`, `close`) · tout ce que les
  tâches 1 à 11 ont livré.
- Produit : **aucune signature C++.** Un bilan mesuré, un inventaire recompté, une sonde de
  bout en bout, et les cas nés des survivantes.

- [ ] **Étape 1 : écrire le test qui échoue**

Ici le « test » est **triple**, et les trois sont du code : la sonde de bout en bout, la
campagne de mutation, et le recompte. **Aucun des trois ne passe du premier coup** — une
première campagne a toujours des survivantes, et un inventaire tenu à la main est toujours en
désaccord avec l'éditeur de liens quelque part. C'est le rouge attendu.

```python
# tools/verif_navigateur.py -- section 4, après le contrôle du repli.

        print("\n== 4. Un .html local SE LIT, ses liens se suivent, et « < » revient")

        # DEUX FIXTURES, DÉPOSÉES DANS /var/tmp -- JAMAIS /tmp (tmpfs de
        # 2,7 Go déjà rempli une fois par une compilation d'essai).
        cible = "/var/tmp/termos_j2_sonde_cible.html"
        depart = "/var/tmp/termos_j2_sonde_depart.html"
        with open(cible, "w", encoding="utf-8") as f:
            f.write("<html><head><title>PAGE CIBLE</title></head>"
                    "<body><h1>ARRIVEE</h1><p>Le lien a bien ete suivi.</p></body></html>")
        with open(depart, "w", encoding="utf-8") as f:
            f.write("<html><head><title>PAGE DEPART</title></head><body>"
                    "<h1>DEPART</h1>"
                    "<ul><li>une puce</li><li>une autre</li></ul>"
                    "<blockquote>une citation</blockquote>"
                    "<p><a href=\"termos_j2_sonde_cible.html\">SUIVRE LE LIEN</a></p>"
                    "<script>var jamais_execute = 1;</script>"
                    "</body></html>")

        def tape(texte):
            """Frappe dans la barre d'URL. LA PREMIERE FRAPPE LEVE LA
            SELECTION du texte pre-rempli : sans ce detail, la chaine tapee
            s'ajouterait a l'ancienne URL au lieu de la remplacer."""
            os.write(fd, texte.encode())
            sonde.suivre(fd, 0.4)

        # ON CLIQUE LE TEXTE DE LA BARRE (souris d'abord), on tape, Entree.
        lignes = sonde.suivre(fd, 0.5)
        x_barre, y_barre = sonde.trouve(lignes, "file:///etc/os-release")
        if not check("la barre d'URL est reperable pour y cliquer",
                     x_barre >= 0 and y_barre >= 0):
            return
        sonde.clic(fd, x_barre + 2, y_barre, bouton=0)
        sonde.suivre(fd, 0.5)
        tape("file://" + depart)
        os.write(fd, b"\r")
        sonde.suivre(fd, 1.5)

        vu_h1, texte4 = sonde.grid_has(fd, "DEPART", seconds=4.0)
        sonde.montre(texte4.split("\n") if isinstance(texte4, str) else [],
                     "la page HTML mise en forme")
        check("le titre <h1> de la page est peint", vu_h1)
        # LE MODE LECTURE, PAS UNE PAGE DE TEXTE BRUT : la puce et le filet
        # de citation ne peuvent venir que de web/paint.
        vu_puce, _ = sonde.grid_has(fd, "•", seconds=2.0)
        check("les <li> portent bien un marqueur de liste", vu_puce)
        # LA DECLARATION DU <script>, ET C'EST LA SORTIE VISIBLE DE LA
        # TACHE 9 : le corps du script, lui, ne doit apparaitre NULLE PART.
        vu_script, texte_s = sonde.grid_has(fd, "script ignor", seconds=2.0)
        check("la page DIT qu'un script a ete ignore", vu_script)
        check("le CORPS du script n'est jamais peint",
              "jamais_execute" not in (texte_s if isinstance(texte_s, str) else ""))
        # LE <title> REEL, A LA PLACE DE LA CONSTANTE (tache 11).
        vu_titre, _ = sonde.grid_has(fd, "PAGE DEPART", seconds=2.0)
        check("la barre de titre porte le <title> de la page", vu_titre)

        # LE CLIC SUR LE LIEN -- ⚠️ CHERCHE DANS LA GRILLE REJOUEE, JAMAIS
        # DANS LE FLUX BRUT : une trame positionne le curseur, elle n'a
        # aucun retour a la ligne.
        lignes = sonde.suivre(fd, 0.5)
        x_lien, y_lien = sonde.trouve(lignes, "SUIVRE LE LIEN")
        if not check("le lien est repere dans la grille", x_lien >= 0 and y_lien >= 0):
            return
        sonde.clic(fd, x_lien + 3, y_lien, bouton=0)
        sonde.suivre(fd, 1.5)
        vu_arrivee, _ = sonde.grid_has(fd, "ARRIVEE", seconds=4.0)
        check("le clic sur le lien a charge la page cible", vu_arrivee)
        vu_url, _ = sonde.grid_has(fd, "termos_j2_sonde_cible.html", seconds=2.0)
        check("la barre d'URL montre la nouvelle adresse", vu_url)

        # ET ON REVIENT PAR « < » -- le bouton, pas le raccourci : ce sont
        # les trois sites morts de l'App qui sont en jeu.
        lignes = sonde.suivre(fd, 0.4)
        x_ret, y_ret = sonde.trouve(lignes, "<")
        if not check("le bouton « < » est repere", x_ret >= 0 and y_ret >= 0):
            return
        sonde.clic(fd, x_ret, y_ret, bouton=0)
        sonde.suivre(fd, 1.5)
        vu_retour, _ = sonde.grid_has(fd, "DEPART", seconds=4.0)
        check("« < » a ramene a la page de depart", vu_retour)
```

```python
# /var/tmp/campagne_j2.py -- copie de tools/mutation.py, remplie.
# ⚠️ LES CINQ REGLES DE L'EN-TETE DE mutation.py S'APPLIQUENT TOUTES :
#   1. COMMITER AVANT (arbre propre).
#   2. `rm -rf /var/tmp/sshos-mutation-bak` AVANT -- la garde `isdir()` se
#      desarme en silence sur un repertoire EXISTANT MAIS VIDE.
#   3. restaurer par copyfile + utime, JAMAIS copy2 (copy2 preserve la
#      mtime, make ne recompile pas, le binaire teste RESTE MUTE).
#   4. NE RIEN LIRE DANS src/ PENDANT LA CAMPAGNE.
#   5. VERIFIER LE FILTRE.
# ⚠️ ET AVANT DE LA CROIRE : `pgrep -af campagne_j2` -- un travail de fond
#    survit a un redemarrage et continue de muter src/ sous les doigts.
BAK = "/var/tmp/sshos-mutation-bak"
FILES = [
    "src/web/text/decoder.cpp",
    "src/web/dom/document.cpp", "src/web/dom/mutation.cpp", "src/web/dom/host.cpp",
    "src/web/html/input_stream.cpp", "src/web/html/tokenizer.cpp",
    "src/web/html/tree_builder.cpp", "src/web/html/parser.cpp",
    "src/web/paint/reading_mode.cpp",
    "src/web/engine/make_page.cpp", "src/web/engine/html_page.cpp", "src/web/engine/page.cpp",
    "src/web/renderer/renderer.cpp", "src/web/loader/loader.cpp",
    "src/apps/browser/browser.cpp",
]
# ⚠️ UN FILTRE TROP ETROIT REND DES SURVIVANTES QUI N'EN SONT PAS. Arrive
# le 14 aout 2026 avec ["files_"] qui ne voyait pas les cas "copy_".
FILTERS = ["web_", "browser_"]

D = "src/web/dom/mutation.cpp"
H = "src/web/dom/host.cpp"
I = "src/web/html/input_stream.cpp"
P = "src/web/html/parser.cpp"
G = "src/web/engine/html_page.cpp"
L = "src/web/paint/reading_mode.cpp"
R = "src/web/renderer/renderer.cpp"

# (nom, fichier, motif EXACT, remplacement). DRY=1 verifie que chaque motif
# existe EXACTEMENT une fois -- le lancer AVANT la campagne, et corriger
# tout motif que le texte reel du depot ne porte pas mot pour mot.
M = [
 ("M1 la reprise de mise en page redevient inconditionnelle", R,
  "st.needs_layout = (h != Halt::Done);", "st.needs_layout = false;"),
 ("M2 la compaction oublie de rebaser base_", I,
  "  base_ += drop;                                      // (2)\n", ""),
 ("M3 la compaction oublie de rebaser les points d'insertion", I,
  "  for (size_t& ip : insertion_points_) ip -= drop;    // (3)  ip >= pos_ > drop\n", ""),
 ("M4 l'ecriture insere a pos_ au lieu du point d'insertion", I,
  "insert_at(insertion_points_.back(), utf8);", "insert_at(pos_, utf8);"),
 ("M5 le point d'insertion n'avance plus apres l'ecriture", I,
  "    if (ip >= at) ip += utf8.size();", "    if (false) ip += utf8.size();"),
 ("M6 la marque ne remonte plus les ancetres", D,
  "for (NodeId a = n; a.valid(); a = doc_.slots_[a.index].parent) {",
  "for (NodeId a = n; a.valid(); a = kNullNode) {"),
 ("M7 remove() marque l'enfant au lieu de l'ancien parent", D,
  "  if (ancien.valid()) touch(ancien, ++doc_.revision_);\n  return true;\n}\n\nbool Mutation::set_attr",
  "  touch(child, ++doc_.revision_);\n  return true;\n}\n\nbool Mutation::set_attr"),
 ("M7bis l'arret anticipe de touch() disparait", D,
  "    if (s.subtree >= rev) break;          // L'ARRET ANTICIPE\n", ""),
 ("M8 insert_before() accepte une poignee morte", D,
  "  if (!doc_.alive(parent) || !doc_.alive(child)) return false;\n", ""),
 ("M9 le bloc ne se rebatit plus sur un changement de largeur", L,
  "|| b.built_at_cols != cols", "|| false"),
 ("M10 pump() ne refuse plus la reentree pendant une suspension", P,
  "  if (suspended_) {\n    ++reentry_refusals_;\n    return ParseStatus::AwaitingScript;\n  }\n",
  ""),
 ("M11 resume_after_script() ne depile plus le point d'insertion", P,
  "  in_.pop_insertion_point();\n", ""),
 ("M11bis la pile d'elements ouverts n'est plus revalidee", P,
  "  tb_.revalidate_open_elements();\n", ""),
 ("M12 la page ne reprend plus apres un script", G,
  "        parser_.resume_after_script();\n", ""),
 ("M13 la rangee du script disparait", L,
  '  } else if (nom == "script") {', "  } else if (false) {"),
 ("M13bis le script redevient un sous-arbre ecarte", L,
  'return n == "head" || n == "style" || n == "title" ||',
  'return n == "head" || n == "style" || n == "title" || n == "script" ||'),
 ("M14 le pont accepte un nom jamais annonce", H,
  "  return HostStatus::NoSuchProperty;\n}\n\n}  // namespace sshos::web::dom",
  "  return HostStatus::Ok;\n}\n\n}  // namespace sshos::web::dom"),
 ("M15 le pont ne rejette plus une poignee perimee (get)", H,
  "  if (!doc_->alive(self)) return HostStatus::StaleHandle;\n"
  "  const NodeKind k = *doc_->kind(self);\n", "  const NodeKind k = *doc_->kind(self);\n"),
 ("M16 le clic ne remonte plus jusqu'a l'ancre", G,
  "    const std::optional<dom::NodeId> p = doc_.parent(n);\n"
  "    if (!p) break;\n    n = *p;\n", "    break;\n"),
 ("M17 un lien de fragment recharge toute la page", R,
  "if (st.current_url && st.page && same_document(*st.current_url, dest)) {",
  "if (false) {"),
 ("M18 une navigation neuve n'oublie plus la pile « avancer »", R,
  "                       st.forward.clear();\n", ""),
 ("M19 le titre monstrueux n'est plus tronque", R,
  "clamp_title(brut)", "std::string(brut)"),
 ("M20 le fragment n'est plus consomme apres son application", R,
  "          st.pending_fragment.reset();\n", ""),
]
```

```bash
# LE RECOMPTE DES TREIZE, EN TROIS MESURES INDÉPENDANTES.
# ⚠️ Chaque entrée du §15.1 porte SUR PLACE, dans le code, le marqueur exact
#    « ORPHELINE DÉCLARÉE » (le gabarit de page.hpp:77-100), le nom de son
#    futur appelant AVEC son fichier, et L'EXIGENCE EXPLICITE DE RETIRER LE
#    PARAGRAPHE quand cet appelant arrive.

# (a) Le compte des paragraphes, recompté -- jamais cité.
grep -rn "ORPHELINE DÉCLARÉE" src/web/ | wc -l

# (b) Ce que l'éditeur de liens en dit. LIER `termos`, JAMAIS `termos_tests`
#     -- lier le binaire de test garde TOUT vivant, ce qui est précisément
#     l'illusion qui a caché vingt-quatre défauts.
python3 tools/atteignabilite.py

# (c) L'ÉPREUVE CONTRE UN RETRAIT CONNU, sans laquelle (b) ne se croit pas.
#     `balayage.py` a menti DEUX fois ; un outil de vérification qu'on
#     n'éprouve pas dérive.
rm -rf /var/tmp/essai_atteignabilite && mkdir -p /var/tmp/essai_atteignabilite
git archive HEAD src tests tools CMakeLists.txt | tar x -C /var/tmp/essai_atteignabilite
# On retire LE SEUL appelant de production d'un symbole NON VIRTUEL dont la
# réponse est connue : Document::element_by_id(), appelé une seule fois, par
# HtmlPage::row_of_fragment().
python3 - <<'PY'
import io
p = "/var/tmp/essai_atteignabilite/src/web/engine/html_page.cpp"
s = io.open(p, encoding="utf-8").read()
vieux = "  const dom::NodeId cible = doc_.element_by_id(id);"
assert s.count(vieux) == 1
io.open(p, "w", encoding="utf-8").write(
    s.replace(vieux, "  const dom::NodeId cible = dom::kNullNode;  (void)id;"))
PY
python3 tools/atteignabilite.py --racine /var/tmp/essai_atteignabilite
# ATTENDU : « element_by_id » RESSORT comme inatteignable. S'il ne ressort
# pas, c'est l'OUTIL qui est faux, pas l'inventaire -- et (b) ne vaut rien.
```

⚠️ **Ce que `atteignabilite.py` ne pourra JAMAIS voir, et qui doit être écrit dans le rapport
autant que dans sa docstring** : les **cinq virtuelles de `HostObject`** sont référencées par
la vtable de `DomHost` même si personne ne les appelle. **L'orpheline n° 4 — la plus grosse du
jalon — est hors de sa portée.** Son filet reste O5. Les trois entrées qui sont des *branches*
(n° 7, 8, et la moitié « frontière de réseau » du n° 9) et les deux qui sont des *champs*
(n° 10, 12) lui échappent pour la même raison : il compte des **sections**, pas des chemins.
**Un inventaire qui prétendrait que l'outil les couvre serait un constat sourcé et faux — ce
dépôt en a déjà produit un.**

- [ ] **Étape 2 : le lancer et constater l'échec**

Lancer, dans cet ordre — **jamais derrière un tube, jamais en tâche détachée** (`&`, `nohup`,
`disown` : trois implémenteurs l'ont fait au J1, l'un a laissé `src/` muté en pleine campagne
et produit un échec indiscernable d'un vrai défaut) :

```bash
git status --porcelain          # ARBRE PROPRE : la sauvegarde n'est fiable que là
rm -rf /var/tmp/sshos-mutation-bak
DRY=1 python3 /var/tmp/campagne_j2.py       # chaque motif exactement une fois
python3 -u /var/tmp/campagne_j2.py > /var/tmp/campagne_j2.log
tail -30 /var/tmp/campagne_j2.log
```

Attendu : **ÉCHEC sur les trois fronts, et c'est le rouge normal d'une première passe.**
- La campagne imprime « `=== N survivants, K cassees ===` » avec **N > 0**. Une survivante est
  presque toujours **un trou de test**, pas une équivalence — 2 sur 246 seulement l'étaient au
  jalon 3. ⚠️ Une mutation qui **ne compile pas** n'est **pas** une survivante : `-Werror`
  refuse une variable devenue inutilisée, c'est une mutation **invalide**, comptée à part. Si
  *toutes* les mutations sont invalides, c'est **la base** qui ne compile pas.
- Le recompte : `grep -c "ORPHELINE DÉCLARÉE"` ne rend **pas** 13 (des paragraphes manquent, ou
  un a été écrit deux fois), et `atteignabilite.py` nomme des symboles de `src/web/` qui
  n'ont **aucun** paragraphe.
- `python3 tools/verif_navigateur.py` : « `ECHEC` » sur au moins une des dix nouvelles lignes
  de la section 4.

- [ ] **Étape 3 : l'implémentation minimale**

Il n'y a rien à implémenter ; il y a **quatre choses à conclure**, et chacune laisse une trace.

**(a) Chaque survivante devient un cas, ou une équivalence déclarée SUR PLACE.** Pas dans le
rapport : dans le fichier, en face du code que la mutation n'a pas tué. ⚠️ **Prédiction utile
pour lire la campagne** (§16.4) : taux de mise à mort proche de **100 % dans le tokeniseur** —
muter une transition *doit* être mordu par O1 et par html5lib — et **bas dans `TreeBuilder`** :
la récupération d'erreur pragmatique a des branches **équivalentes par construction**. C'est
là que les survivantes enseigneront quelque chose ; ailleurs, ce sont des trous.
⚠️ **La campagne ne compile qu'en Release : elle ne verra AUCUN défaut de mémoire des
poignées.** M15 en particulier peut « survivre » en Release et être un vrai
use-after-poison sous ASan. Rejouer les survivantes du DOM et du pont sous `build-debug`
**avant** de les déclarer équivalentes.

**(b) L'inventaire des treize est réconcilié, dans les deux sens.** Un symbole que
`atteignabilite.py` nomme et qui n'a pas de paragraphe est **soit** une quatorzième orpheline
à déclarer, **soit** du code à supprimer — jamais un silence. Un paragraphe sans symbole
correspondant est **soit** une entrée dont l'appelant est arrivé (le paragraphe **doit être
retiré**, c'est l'exigence que chacun porte), **soit** une entrée hors de portée de l'outil
(les cinq virtuelles, les trois branches, les deux champs), **et elle se déclare telle**.

⚠️ **Et ce ne sont pas les treize de la conception.** Celle-ci en listait treize aussi, mais son
n° 12 était `Document::last_modified()`, que la **décision 7 coupe** : elle n'est plus
déclarée, elle n'est plus écrite. Sa place est prise par `PendingScript::element`. **Treize,
donc, mais pas les mêmes treize** — et c'est exactement pourquoi ce recompte existe.

**(c) La sonde passe, et elle ne tue pas la session de l'utilisateur.**

```bash
~/.local/bin/termos --status        # LE LANCEUR, jamais ~/.local/libexec/termos,
                                     # qui repond « aucun demon » alors que le bureau
                                     # tourne (seul le lanceur pose TERMOS_BOOT_ID)
python3 -u tools/verif_navigateur.py
~/.local/bin/termos --status        # LE MEME pid. Quatre sondes ont deja tue la
                                     # session de travail de l'utilisateur.
```

**(d) La mesure, et elle porte sur DEUX grandeurs comparables ou elle ne porte pas.**

```bash
# LES DEUX FIXTURES SONT MESUREES PAR LE MEME CHEMIN DE CODE, A LA MEME
# GEOMETRIE (100x36 de CONTENU), AVEC LA MEME IMPUTATION -- bytes_par_rangee()
# pour le numerateur, CONTENT_W * CONTENT_H pour le denominateur.
# ⚠️ C'EST LA SEULE RAISON POUR LAQUELLE LEUR RAPPORT VEUT DIRE QUELQUE CHOSE.
# Le bilan du J1 avait divise une rafale de TERMINAL ENTIER par un compte de
# cellules de CONTENU SEUL et annonce 1,30x la reference la ou la mesure
# honnete donne 1,00x. Deux grandeurs jamais comparables.
python3 -u tools/mesure_bande_passante.py --page /var/tmp/termos_j2_mesure.txt
python3 -u tools/mesure_bande_passante.py --page /var/tmp/termos_j2_mesure.html
```

Les deux fixtures portent **le même texte**, l'une en `text/plain`, l'autre balisée en
`h1`/`p`/`ul`/`blockquote` — c'est ce qui fait de leur rapport la mesure du **coût du mode
lecture**, et non celle de deux documents différents. **Le rapport se rapporte avec ses deux
numérateurs et ses deux dénominateurs**, jamais seul : un facteur nu ne se vérifie pas.

**(e) Les outils de vérification sont éprouvés contre une réponse connue, tous.**
⚠️ **Trois outils de vérification de ce projet ont été pris en défaut, chacun à son tour. C'est
le motif, pas l'accident.**

```bash
python3 tools/couches.py --strict        # rc=0 attendu
python3 tools/couches.py --essai         # rc NON NUL, et il NOMME l'arete R-C1 fabriquee
python3 tools/atteignabilite.py --racine /var/tmp/essai_atteignabilite   # element_by_id ressort
# balayage.py : le critere est « AUCUN CANDIDAT NEUF », jamais « aucun
# candidat ». Il sortait deja non nul avant la premiere ligne de src/web/
# (18 candidats, dont 14 a trancher a la main) : exiger zero n'a jamais ete
# atteignable, et l'exiger etait une erreur du plan du J1.
rm -rf /var/tmp/essai_bal && mkdir -p /var/tmp/essai_bal
git archive <commit d'avant le jalon 2> src tests | tar x -C /var/tmp/essai_bal
python3 tools/balayage.py --racine /var/tmp/essai_bal | tail -1     # la reference
python3 tools/balayage.py | tail -1                                  # apres
# ⚠️ ET NE PAS LIRE SON SILENCE COMME UNE PREUVE D'APPELANT : il indexe par
# nom NU, sans portee. `next`, `append`, `close`, `pos`, `peek`, `remove`,
# `destroy`, `get`, `set`, `write`, `state`, `data`, `parent`, `span`,
# `title` ont TOUS des homonymes appeles ailleurs dans src/.
nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep web
# ATTENDU : RIEN. Un constructeur global non trivial sous src/web/ (la table
# des 2 231 entites) s'executerait DANS LE DEMON, a chaque demarrage du
# bureau, y compris quand aucun navigateur n'est ouvert.
```

- [ ] **Étape 4 : le relancer et constater le succès**

```bash
# LA SUITE ENTIERE, EN RELEASE PUIS SOUS ASan/UBSan. Le critere est
# « ZERO ECHEC » -- aucun compte de tests n'est ecrit nulle part.
cmake --build build-release -j"$(nproc)" && time ./build-release/termos_tests
cmake --build build-debug   -j"$(nproc)" && time ./build-debug/termos_tests
# LE FUZZ A LA DEMANDE, une fois, avant de clore :
TERMOS_FUZZ_ITERS=1000000 ./build-release/termos_tests web_html_fuzz_
# LA CAMPAGNE REJOUEE : plus une seule survivante inexpliquee.
python3 -u /var/tmp/campagne_j2.py > /var/tmp/campagne_j2_bis.log
tail -30 /var/tmp/campagne_j2_bis.log
# ⚠️ APRES TOUT ARRET ANORMAL D'UNE CAMPAGNE, AVANT DE CROIRE QUOI QUE CE SOIT :
for f in $(sed -n 's/^ *"\(src[^"]*\)".*/\1/p' /var/tmp/campagne_j2.py); do
  diff -q "/var/tmp/sshos-mutation-bak/$(echo "$f" | tr / _)" "$f"
done
```

Puis **le bilan**, dans `docs/REPRISE-NAVIGATEUR.md`. ⚠️ **À remplir en le MESURANT, jamais en
le citant : ce dossier a déjà menti trois fois sur des totaux.** Chaque case porte la commande
qui l'a produite, à côté du chiffre.

```
BILAN DU JALON 2 -- « l'arbre, et une page qui se lit »

Taches ................................. 13
Cas ajoutes ............................ ___
    (grep -ch '^TEST(' tests/*.cpp | awk '{s+=$1} END {print s}'  APRES,
     moins la MEME commande sur /var/tmp/essai_bal  AVANT)
Suite, Release ......................... ___ s, 0 en echec
Suite, ASan/UBSan ...................... ___ s, 0 en echec
Fuzz du tokeniseur ..................... ___ iterations, 0 plantage, 0 fuite

Mutations jouees ....................... ___
    mortes ............................. ___
    survivantes devenues des cas ....... ___
    equivalences declarees SUR PLACE ... ___
    invalides (-Werror) ................ ___
    (rejouees sous ASan : ___ , dont ___ etaient de vraies mortes)

Deux comptes que le PLAN rend faux, et que ce recompte corrige
    « les 37 sites layout( de test_web_page.cpp » (§5.1 de la spec, et la
      table des treize taches de l'ossature) ........ 37 est le compte de la
      CHAINE ; les APPELS sont 29, huit occurrences etant dans des
      commentaires. Recompte : grep -o 'layout(' = ___ ,
      grep -n '\.layout(' = ___
    « neuf sur onze » (§8.4 : les verbes de Mutation qui ont un appelant de
      production au J2) ............................ le redemarrage
      d'encodage NE donne PAS d'appelant a
      revalidate_open_elements() (tache 3, divergence declaree) : c'est
      HUIT sur onze, plus celui que la tache 9 apporte. Recompte : ___

Inventaire des orphelines
    paragraphes « ORPHELINE DECLAREE » . ___   (attendu : 13)
    nommees par atteignabilite.py ...... ___
    hors de portee de l'outil, declarees ___   (les 5 virtuelles de HostObject,
                                                les 3 branches, les 2 champs)
    quatorziemes trouvees .............. ___   (declarees, ou supprimees)
    epreuve du retrait connu ........... element_by_id ressort : oui / non

kFeedSlice (tache 5) ................... ___ octets, MESURE
    10 passes, 4 formes de document ; MINIMUM ___ ms / MAXIMUM ___ ms,
    RAPPORTES SEPAREMENT ; pire intervalle entre deux Interrupt::poll() : ___ ms
kMaxWrittenBytes ....................... 8 Mio, NON MESURE, NON MESURABLE AU J2
    (aucun producteur d'ecriture ; le J3 le mesure. NE PAS LE CITER
     COMME UN FAIT : le premier releve de kMaxFileBytes avait grave
     « 230,0 ms » comme un fait alors que c'etait du bruit.)

Bande passante -- CONTENU SEUL, 100x36, imputation bytes_par_rangee()
    text/plain, repeint complet ......... ___ o/trame, ___ o/cellule
    text/html (mode lecture), idem ...... ___ o/trame, ___ o/cellule
    rapport html / plain ................ ___ x
    ⚠️ MEME GEOMETRIE, MEME IMPUTATION, MEME CHEMIN DE CODE : c'est la
      SEULE raison pour laquelle ce rapport veut dire quelque chose.

Outils eprouves contre une reponse connue
    couches.py --essai .................. rc non nul, arete R-C1 nommee : oui / non
    atteignabilite.py --racine <retrait> . element_by_id ressort : oui / non
    balayage.py, candidats NEUFS ........ ___   (le critere n'est PAS zero)
    nm | grep _GLOBAL__sub_I_ | grep web . vide : oui / non
    verif_navigateur.py ................. bureau reel INTACT (meme pid) : oui / non
```

**Et ce qu'il faut dire à la clôture parce qu'on l'a dit à l'ouverture** : à la fin du jalon 2,
le navigateur **lit** des pages ; il ne les **peint** toujours pas. Aucune couleur, aucune
image, aucune feuille de style, **aucun script exécuté**. Une page du web réel s'affiche en
noir et blanc, sans colonnes. Le mode lecture n'est pas jetable — il reste le repli pour
`text/plain`, la base de l'arbre d'accessibilité, et le rendu du jour où la mise en page rendra
les armes. **La première vraie page en couleurs, c'est le jalon 4**, et c'est exactement l'objet
du jalon 3 d'y arriver avec chaque couture de celui-ci **enfin appelée**.

- [ ] **Étape 5 : commiter**

```bash
git add tools/verif_navigateur.py tools/mesure_bande_passante.py \
        docs/REPRISE-NAVIGATEUR.md src tests
git commit -m "test(navigateur): la campagne du jalon 2, le recompte des treize et le bilan mesure"
```

⚠️ **`/var/tmp/campagne_j2.py` n'est PAS commitée** : c'est une copie de travail de
`tools/mutation.py`, comme son usage l'exige (`cp tools/mutation.py /var/tmp/ma_campagne.py`).
Ce qui rentre dans le dépôt, ce sont **les cas nés des survivantes** et **les équivalences
déclarées sur place**, jamais la liste des mutants.

---
