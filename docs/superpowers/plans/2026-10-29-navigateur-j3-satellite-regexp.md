# Navigateur — jalon 3, satellite `RegExp` (`web/js/regex`) — plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal :** à la fin de ce satellite, `js::Vm` a son second moteur — un compilateur de motifs et une
machine de retour arrière à **pile explicite**, dans un module **feuille** `src/web/js/regex/` —
et tout ce qui en dépend : les littéraux `/…/`, `RegExp` (constructeur, `exec`, `test`,
`toString`, `lastIndex`), et les formes **à motif** de `String.prototype.{match, replace, search,
split}`. Les refus nommés que les phases A et B posent sur ces formes **disparaissent** ici, chacun
avec le cas de son comportement réel. Le J3 **ne se clôt pas** sans ce satellite (§25.1).

**Architecture :** `web/js/regex` ne connaît ni valeur, ni tas, ni compilateur, ni machine : un
motif et un sujet sont des `std::u16string_view`, une capture est une paire d'indices, le résultat
d'un appariement est une **fonction pure** de (programme, sujet, bornes) — ce qui rend l'abandon et
le rejeu d'un appariement interrompu **sûrs** (§11.5). Côté `web/js`, une cellule `Regex` porte le
programme (emprunté au `Chunk` d'un littéral, ou possédé par un `new RegExp`), et l'amorce de la
phase B porte les **habillages** JavaScript (`RegExp`, `exec`, `test`, `match`, `replace`, `search`,
`split`) autour de quelques intrinsèques `%Regex…` en C++ : partout où ES5.1 peut exécuter du code
utilisateur (`ToInteger(lastIndex)`, `ToString(pattern)`, la fonction de remplacement), c'est du
JavaScript, jamais un natif qui rappelle la machine (§9.5).

**Tech Stack :** C++20, zéro dépendance, glibc/Linux. Cadre de test maison (`TEST`, `CHECK`,
`CHECK_EQ`, `REQUIRE`) de `tests/harness.hpp`. CMake globe `src/**/*.cpp` **récursivement**
(`CMakeLists.txt:17`, `file(GLOB_RECURSE CORE_SOURCES …)`) : `src/web/js/regex/*.cpp` entre dans
`sshos_core` sans toucher `CMakeLists.txt`. Les tests restent **à plat** (`CMakeLists.txt:26`,
`file(GLOB TEST_SOURCES … tests/test_*.cpp)`, non récursif).

**Spec :** `docs/superpowers/specs/2026-09-05-jalon-3-javascript-design.md` — l'autorité sur le
*quoi* : §11 entier, §12.1, §12.4, §12.9, §16.1, §20, §24.5, §24.6, §25.1, §25.2 bis. **Revue** :
`docs/superpowers/notes/2026-09-06-revue-spec-j3.md`, corrections D.2 portées où elles mordent
(M12, M13, m19, m20, m21, m22, et la question ouverte de sa ligne 557). **Le code livré par la phase
A** (`src/web/js/*.hpp`, HEAD de `navigateur-j3-phase-a`) et **les interfaces que le plan de la
phase B promet** (`docs/superpowers/plans/2026-10-29-navigateur-j3-phase-b-la-bibliotheque.md`,
tâches 10a, 10b, 11a, 11b, 11c, 11e, 12a, 12b, 16, 17a, 17b) sont l'autorité sur les **signatures** : ce plan
est écrit contre elles. Toute signature marquée **« neuve »** est inventée ici, et dit où elle
s'insère.

**ECMA-262 5.1, cette fois OUVERT.** La revue du 6 septembre écrivait (l.557) qu'aucune copie
n'existait et que ses numéros venaient de mémoire. Ce plan cite le texte HTML officiel
(`https://262.ecma-international.org/5.1/`), téléchargé dans `/var/tmp/regexp-plan/es51.html` et
réduit en texte (`es51.txt`, 12 287 lignes) le 29 octobre 2026 — **hors du dépôt** (ni vendu, ni
commité) ; chaque `ES5.1 §N` ci-dessous a été relu dans ce texte. Un implémenteur qui doute
retélécharge la même page.

**Le code de ce plan a été ÉPROUVÉ, pas seulement écrit.** Le compilateur de motifs (R1), la machine
(R2) et la casse (R3) ci-dessous ont été compilés dans `/var/tmp/regexp-plan/m/` sous
`-Wall -Wextra -Wpedantic -Werror`, puis : (1) les cas de `tests/test_web_js_regex.cpp` donnés ici
passent tous sous ASan/UBSan `-O0` contre ce code (~10 s) ; (2) un différentiel contre Node
v20.20.0 sur 559 couples (motif, sujet), drapeaux `""`, `m` et `i`, rend **0 écart d'appariement** —
et, depuis la décision du contrôleur sur l'annexe B (n° 9), un second différentiel de 2 040 couples
visant les extensions (les 13 motifs que la grammaire stricte refusait, et 47 autres) rend lui aussi
**0 écart** ; au total **2 599 couples, 0 écart**, et les 21 cas de la feuille passent sous ASan ; (3) deux mutations de `LookEnd` (troncature retirée, journal
jeté) font rougir les cas qui les visent. La table de casse de cet essai venait de Node, pas de la
tâche 10b : **les cas de R3 doivent être revus au rouge contre la vraie table** (Unicode 15.1.0).
⚠️ **Ce qui n'a PAS été éprouvé** : tout ce qui touche `web/js` hors de la feuille (R4a, R4b, R5) —
ces tâches s'écrivent contre des signatures de la phase B qui n'existent pas encore ; leurs résultats
attendus viennent de Node **corrigés à la main là où ES5.1 diffère** (chaque correction est dite au
cas), et sont **à vérifier au rouge**. Un écart s'y signale au rapport avec la commande qui le
prouve — jamais en s'y conformant en silence.

**Socle :** la **même branche que la phase B** (`navigateur-j3-phase-b`, partie de
`navigateur-j3-phase-a` — plan B, « Socle »), **entre ses tâches**, dans l'ordre d'entrelacement
ci-dessous. Aucune branche à part : le satellite consomme `case_table.hpp`, `canonicaliser()`,
`number.hpp`, `native.hpp`, l'amorce et les descripteurs de la phase B au fur et à mesure qu'ils
sont livrés, et la phase B (16, 17a, 17b) doit voir le satellite.

---

## Décisions du contrôleur contestées ou affinées — à lire AVANT les tâches

Le brief (`.superpowers/sdd/regexp-plan-brief.md`, décisions S1 à S9) a été lu contre la spec, le
texte d'ES5.1, le code livré et le plan B. Voici ce qui n'a pas été suivi tel quel, avec la preuve.
Le reste est porté tel quel, chaque décision à sa tâche.

1. **S1, dépendances de R4 — AFFINÉE : R4 vient APRÈS 12b, pas après 11b.** (a) `exec` ne peut pas
   être un natif C++ : ES5.1 §15.10.6.2 étape 5 fait `ToInteger(lastIndex)`, et `lastIndex` est
   **inscriptible** (§15.10.7.5) — sa **valeur** peut être `{valueOf: f}`. Le §12.9 de la spec
   n'interdit que l'**accesseur** (`configurable: false`), pas une valeur objet. Donc `exec`/`test`
   sont des **habillages JavaScript** autour d'un intrinsèque (`%RegexExecRaw`, que le §12.4 de la
   spec nomme déjà), donc ils exigent l'amorce et `%nom` (**12a**). (b) Le cas porteur du §12.9
   (`Object.defineProperty(re, 'lastIndex', {get: f})` → `TypeError`) exige `defineProperty`
   (**12b**). (c) Le constructeur `RegExp` est lui aussi un habillage : §15.10.4.1 fait
   `ToString(pattern)` (du JS) **sauf** si `pattern` est une RegExp, et §15.10.3.1 ne diffère de
   §15.10.4.1 que pour un **appel** — d'où l'intrinsèque neuve `%IsConstructCall`. Les autres
   dépendances de S1 sont confirmées : R1 après 10a (il consomme `est_blanc`, `number.hpp`) et 10b
   (l'ordre seulement : R1 ne consomme pas encore la casse), R3 après 10b, R5 après 12b.
   **R6 est scindée** : R6a (le fuzz, qui ne dépend que de la feuille et de R5) n'attend pas 17a ;
   R6b (test262 §15.10, le banc, la clôture) vient après 17a.
2. **S2, le module feuille — AFFINÉE sur trois points, et deux trous d'outil MESURÉS.**
   (a) La feuille inclut aussi **`web/js/number.hpp`** (pour `est_blanc` : `\s` est
   WhiteSpace ∪ LineTerminator, ES5.1 §15.10.2.12, la **même** liste que `trim()` et `ToNumber`
   — une seule définition dans le moteur) et un en-tête **neuf `web/js/bornes.hpp`** : la spec veut
   « la MÊME » `kMaxNestingDepth` (§11.3) et elle vit aujourd'hui dans `ast_parser.hpp:22`, que la
   feuille n'a pas le droit d'inclure — R1 l'y **déplace**. Elle n'inclut **pas** les valeurs
   (`value.hpp`) : elle n'en a aucun usage. (b) **`couches.py` est AVEUGLE au sous-répertoire** :
   `couche()` rend `"web/js"` pour `web/js/regex/x.cpp` (`tools/couches.py:174-177`, deux segments
   sous `web/`), et `scan()` **jette** les arêtes de même couche (`tools/couches.py:219`,
   `if c_de != c_vers …`) — une arête `web/js/regex → web/js/vm.hpp` n'atteint même pas `refus()`.
   R1 ajoute la couche `web/js/regex`, la règle `_regex_interdit`, ses en-têtes permis, et un
   **témoin sur disque** (`essai_disque`) rouge-puis-vert (§18.4). (c) **`hermeticite.py` est
   AVEUGLE aussi, autrement** : il globe `src/<module>/*.cpp` **non récursivement**
   (`tools/hermeticite.py:59`) — un `.cpp` de `src/web/js/regex/` n'est mesuré par **rien**. R1
   ajoute le module `web/js/regex` à `AUTORISE`, son témoin, et une garde : un sous-répertoire de
   `src/web/js/` ou `src/web/bind/` qui porte un `.cpp` sans module déclaré **fait échouer** l'outil.
   (d) La spec se contredit sur l'emplacement : §4.6 (l.376) écrit `src/web/js/regex.hpp`,
   `regex_compile.cpp`, `regex_exec.cpp` **à plat**, §25.1 et §25.2 bis écrivent `web/js/regex`.
   Retenu : le **sous-répertoire** (le brief, et la seule forme qu'un outil puisse garder) ; les
   noms de fichiers du §4.6 sont gardés dedans. À reporter au §4.6 à la clôture (R6b).
3. **S3, le programme n'est pas une cellule — CONFIRMÉE, et l'appartenance PRÉCISÉE.** La spec
   (§8, l.855-856) range les programmes des littéraux **dans le `Chunk`** ; deux évaluations
   « partagent le programme, jamais l'état » (§11.6). Retenu : `Chunk::motifs` (neuf) possède les
   programmes des littéraux, chargés au scellement ; la cellule `Regex` d'un littéral **emprunte**
   son programme et **trace son `Chunk`** (sinon un littéral qui survit à son script pendrait) ;
   celle d'un `new RegExp` le **possède** (`std::unique_ptr`) et le charge à `octets()`. Et un point
   que S3 ne dit pas : **`RegExp.prototype` est lui-même une RegExp** (ES5.1 §15.10.6 : « The RegExp
   prototype object is itself a regular expression object; its [[Class]] is "RegExp" », valeurs
   initiales « as if … new RegExp() ») — la Vm en crée une, de motif vide, à sa construction.
4. **S4, l'interruption — CONFIRMÉE, et une troisième issue NOMMÉE.** La machine rend
   `Trouve`/`PasTrouve`/`Interrompu`/`BudgetEpuise`, **et `PilePleine`** : la pile de retour arrière
   grossit d'une entrée par point de choix et par écriture journalisée — `/(a|b)*/` sur 8 Mi unités
   empilerait de l'ordre de 32 Mi entrées de 16 octets **hors du plafond du tas**. Borne neuve
   **`js::kMaxBacktrackDepth`** (NON MESURÉE, refus nommé), sur le précédent exact de
   `Tracer::gris_` (`heap.hpp:17-20` : vecteur TEMPORAIRE non chargé, borné). Le budget de pas est
   **par appel de `regex_search`** (toutes les positions de départ d'un `exec` partagent le même) :
   « par appel d'appariement » (§11.4). Précision ES5.1 qui touche la règle « `lastIndex` écrit
   APRÈS » : §15.10.6.2 étape 9.a écrit `lastIndex = 0` sur un échec **même sans `g`** — écrit lui
   aussi après la recherche, donc la règle tient.
5. **S5, `kMaxBacktrackSteps` — PORTÉE, avec une valeur proposée et son corollaire de test.**
   Proposée : **100 000 000 pas**, NON MESURÉE, relevée au banc à R6b (protocole §16.2, règle écrite
   avant de regarder). Un essai jetable (une passe, hors protocole, **pas un chiffre à citer**) a
   montré que cet ordre de grandeur se compte en secondes en Release et en dizaines de secondes sous
   ASan : **aucun cas de la suite ne doit épuiser le budget par défaut** — la feuille prend le budget
   en paramètre, et la Vm porte `set_regex_step_budget_for_tests` (neuve). L'écart au §11.4 est
   déclaré tel que la spec l'écrit (§20.1 n° 2), avec `kMaxBacktrackDepth` à côté.
6. **S6, les littéraux — CONTESTÉE : le lexeur N'EST PAS à modifier.** L'ambiguïté division/motif est
   **déjà** tranchée par la phase A, et pas par le jeton précédent : par le **but** que l'analyseur
   passe au lexeur (`lexer.hpp:63`, `enum class Goal : uint8_t { Division, RegExp }`). Le jeton est
   toujours lu avec le but `Division`, et la **seule** position de grammaire qui lit un motif —
   l'opérande, dans `primaire()` — **relit** le `/` ou `/=` avec le but `RegExp`
   (`ast_parser.cpp:316-340`, `relire_en_regex` ; `ast_parser.cpp:1365-1373`). Le nœud `AstKind::Regex`
   existe (`ast.hpp:22-25`) et le lexeur délimite le corps (`lexer.cpp:397-424`). Le seul refus est
   au **compilateur** (`compiler.cpp:450-453`, marqué « ⚠️ RETIRÉ PAR LE SATELLITE R4 »). R4a
   n'écrit donc **rien** dans `lexer.*` ; il porte les cas qui piègent (`a / b / c`, `x = /=/`,
   `(g)/2/1`, `{}` bloc contre objet, la ligne qui commence par `/`) comme **témoins de
   non-régression**, et le dit : ceux qui lisent une division sont déjà verts au rouge. **Le texte,
   vérifié** (la question du brief) : ES5.1 §7.8.5 — « A regular expression literal is an input
   element that is converted to a RegExp object (see 15.10) **each time the literal is
   evaluated** » et « Then each time the literal is evaluated, a new object is created as if by
   the expression `new RegExp(Pattern, Flags)` » ; l'annexe E (incompatibilités avec la 3ᵉ
   édition) : « 7.8.5: Regular expression literals now return a unique object each time the literal
   is evaluated ». ES3 partageait, ES5 crée à chaque évaluation — la spec (§11.6) a raison. Et le
   même §7.8.5 finit par « If the call to new RegExp would generate an error as specified in
   15.10.4.1, the error must be treated as an **early error** (Clause 16) » : un littéral invalide
   est une `SyntaxError` **de compilation** — le script entier ne s'exécute pas.
7. **S7, les refus à retirer — AFFINÉE : le plan B ne porte AUCUNE ligne « ⚠️ RETIRÉ PAR … »
   pour le satellite.** `grep -n "RETIRÉ PAR" docs/superpowers/plans/2026-10-29-navigateur-j3-phase-b-la-bibliotheque.md`
   rend quatre lignes (l.227, 963, 1411, 2038 — aucune ne vise le satellite). Les refus
   réellement posés sur les formes à motif, recensés un par un, et la tâche qui retire chacun :

   | Refus | Où | Retiré par |
   |---|---|---|
   | littéral `/…/` refusé à la compilation | `compiler.cpp:450-453` (phase A), son cas `tests/test_web_js.cpp:343-351` | **R4a** (cas réécrit) |
   | `match`, `search` : `TypeError` « … arrive avec le satellite RegExp » | plan B 11e (la ligne `match`, `search` de sa table des natifs), **sans cas** : un refus temporaire n'a pas de cas (Global Constraints du plan B) | **R5** (natifs retirés ; R5 porte les cas du comportement réel) |
   | `split`, `replace` à motif | plan B 12b, l.2955-2975 : **aucun refus** — `%ToString(separator)` changerait une RegExp en `"/…/"` et rendrait un résultat plausible et faux **dès que R4 crée des RegExp** | **R4b pose** un refus nommé temporaire, **R5 le retire** |
   | `new RegExp` | **aucun** : `RegExp` absent donne le `ReferenceError` générique (`kNomsConnus` ne liste que des noms postérieurs à ES5.1, plan B l.2547-2581) | **R4b** (le vrai constructeur) |
   | le drapeau `i` | **neuf**, posé par R1 (la casse n'arrive qu'à R3), refus nommé sans cas | **R3** |

8. **S8 — AFFINÉE.** (a) O6 (plan B 16, l.3797-3810) compte **chaque ligne** de `kNatives`,
   intrinsèques comprises : les natifs et intrinsèques RegExp y entrent **sans étape d'ajout**, à
   condition que le corpus les atteigne (il les atteint : `test_web_js_regexp.cpp` est un
   `test_web_js*.cpp`). ⚠️ Mais O6 ne voit **pas** les instructions de motif (`RxOp`) : la même
   classe de défaut (« une branche, jamais émise ») y est fermée par un cas propre,
   `web_js_regex_every_instruction_is_reached` (R3), qui **nomme** chaque instruction jamais
   exécutée. (b) O6 exclut des fichiers de son corpus. **Décision du contrôleur : par NOM DE FICHIER EXACT**,
   une liste FERMÉE écrite dans le cas O6 (plan B, tâche 16) : `test_web_js_o6.cpp`,
   `test_web_js_fuzz.cpp` et `tests/test_web_js_regex_fuzz.cpp`. R6a ajoute ce dernier nom à la liste
   si 16 est déjà livrée.
   (c) Le fuzz ne dépend pas de 17a : R6a, avant 12c.
9. **TRANCHÉE PAR LE CONTRÔLEUR (29 octobre 2026) : les EXTENSIONS DE L'ANNEXE B, sur le modèle
   d'ES2015 B.1.4** — échappement d'identité de tout caractère sauf `c` (`\$`, `\-`, `\/`…) ;
   `{`, `}` et `]` littéraux quand ils n'ouvrent ni un quantificateur ni une classe (mais `{2}` en
   tête d'atome reste une erreur, InvalidBracedQuantifier) ; échappements octaux hérités (`\0`…`\377`)
   et `\c` hérité (`\c` sans lettre = un `\` littéral ; `[\c1]`, `[\c_]` dans une classe) ; `\8`,
   `\9` et les rétro-références hors plage lus comme des échappements (octal ou identité) ;
   `(?=…)` et `(?!…)` quantifiables ; dans une classe, `\B` = « B », `\1` octal, et une plage dont
   un bout est un ensemble (`[\d-z]`) = l'union des deux et du `-`. **Licite** : ES5.1 §16, cité sur
   place dans `regex_compile.cpp` ; **déclarée** comme extension délibérée au §20 de la spec par
   17b. Ce n'est pas un quatrième écart. L'historique de la question : La revue (l.557) l'a laissée ouverte, non chiffrée. **Chiffrée ici** : sur les 80
   motifs du premier différentiel, 13 sont refusés par la grammaire stricte (§15.10.1) et acceptés par Node
   (annexe B d'ES2015) : `(?=a)*`, `[\1]`, `[\B]`, `\$`, `\01`, `\2(a)`, `\c`, `\k`, `\u12`, `\x4`,
   `]`, `a{`, `{`. ⚠️ **`\$` en fait partie** : `$` est un IdentifierPart (ES5.1 §7.6), donc
   `IdentityEscape` (« SourceCharacter but not IdentifierPart ») le refuse — or `/\$\{(\w+)\}/` est
   partout dans le web réel. **Et l'extension est LICITE** : ES5.1 §16 — « An implementation may
   extend program syntax and regular expression pattern or flag syntax » (et §2, conformité) ; ce
   ne serait **pas** un quatrième écart. Les 13 motifs apparient désormais **comme Node** (cas
   `web_js_regex_accepts_the_annex_b_extensions` et `web_js_regex_annex_b_extensions_match_as_browsers_do`).
   (Le `\1`…`\9` du §11.2 est plus étroit que la norme : DecimalEscape lit **tout** l'entier — `\10`
   est une rétro-référence s'il y a dix groupes, un échappement octal sinon.)
10. **S9 — CONFIRMÉE, trois précisions.** (a) **Le cas des 100 000 parenthèses ne prouve PAS la
    borne de profondeur** : 100 000 > `kMaxPatternBytes` (65 536), il est refusé par la **taille**,
    avant toute analyse. La sonde serait aveugle au défaut qu'elle couvre. R1 ajoute 257 niveaux et
    60 000 `(` **sous** la taille. (b) **Les numéros d'étape** : le brief écrit « §15.10.2.8 étape
    4-5 ». Le texte : Canonicalize, étape **3** « If u does not consist of a single character,
    return ch » (`ß`), étape **5** « If ch's code unit value is greater than or equal to decimal 128
    and cu's code unit value is less than decimal 128, then return ch » (`ſ`, `ı`, K). `/İ/i` ne
    relève d'**aucune** des deux (la majuscule de `İ` est `İ`) : son cas prouve seulement que `İ` ne
    se replie pas sur `i` par la minuscule — il est gardé, à côté de ceux qui prouvent les deux
    clauses. (c) `/(a*)*b/` sur 30 `a` n'est pas une boucle infinie (le test du vide l'empêche) mais
    une explosion combinatoire : c'est le **budget** qui le borne — cas avec un budget réduit.
11. **NEUVE — la §12.1 de la spec range `RegExp.prototype.{exec, test}` en C++ : CONTESTÉE** (voir
    n° 1 a). Ce qui reste en C++ : l'appariement et la fabrication du résultat (`%RegexExecRaw`), et
    `RegExp.prototype.toString` (ES5.1 §15.10.6.4 ne lit que des propriétés non inscriptibles et non
    configurables : aucun JS possible). À reporter au §12.1 à la clôture.
12. **NEUVE — test262 et les éditions postérieures.** Le fichier d'attentes de 17a n'admet que deux
    raisons (« un écart déclaré (§20.1) ou un défaut à corriger NOMMÉ », plan B l.3897-3901). Le
    corpus amont vérifie la sémantique **courante** : `RegExp.prototype` n'y est plus une RegExp
    (ES2015), un `exec` non global en échec n'y écrit plus `lastIndex`, `new RegExp(/a/, 'i')` n'y
    lève plus. Ce ne sont ni des écarts ni des défauts : ES5.1 dit autre chose. R6b ajoute une
    **troisième** raison admise, « ES5.1 §N dit X ; le fichier vérifie l'édition Y », citée mot pour
    mot, une ligne par fichier.

---

## Ordre d'entrelacement avec la phase B

Le satellite s'exécute **sur la branche de la phase B, entre ses tâches**, dès que ses dépendances
sont livrées. Ordre recommandé (vingt-cinq tâches au total, les huit du satellite en gras) :

> 10a → 10b → **R1** → **R2** → **R3** → 11a → 11b → 11c → 11d → 11e → 11f → 12a → 12b →
> **R4a** → **R4b** → **R5** → **R6a** → 12c → 13 → 14 → 15 → 16 → 17a → **R6b** → 17b

| Tâche | Dépend de (numéros du plan B) | Pourquoi là |
|---|---|---|
| **R1** grammaire, compilateur, bornes, la feuille et ses deux outils | 10a (`est_blanc`), après 10b | la feuille se construit seule, tôt : c'est elle que le fuzz vise |
| **R2** la machine de retour arrière | R1 | |
| **R3** la casse | R1, R2, 10b (`canonicaliser`) | ferme l'orpheline déclarée de 10b **avant** 17b |
| **R4a** la cellule `Regex`, `NewRegex`, les littéraux, `RegExp.prototype` | 11a (Box), 11b (`Object.prototype.toString`), 11c (atomes publics), 12a, 12b, R3 | une RegExp ne doit exister qu'avec la casse complète : sinon `/x/i` serait une SyntaxError livrée |
| **R4b** `RegExp`, `exec`, `test`, `toString`, `lastIndex` | R4a, 11c (`native_throw`), 12a (amorce, `%nom`, `set_own_value`), 12b (`defineProperty`) | décision contestée n° 1 |
| **R5** `match`, `replace`, `search`, `split` à motif | R4b, 12b (habillages `split`/`replace`, `%DenseAppend`, `%ExpandReplacement`), 11d (`apply`) | |
| **R6a** le fuzz du motif, de bout en bout | R5 | avant 16 : O6 voit alors toutes les intrinsèques RegExp |
| **R6b** test262 §15.10, le banc, la clôture du satellite | 17a (le harnais), R6a | avant 17b, qui clôt la phase en voyant le satellite |

⚠️ **17b s'exécute APRÈS R6b** (le plan B le dit désormais en tête, avec cet ordre) : à sa date,
les formes à motif ne sont plus des refus nommés, `canonicaliser` n'est plus une orpheline, ses
commandes `nm` couvrent `src/web/js/regex/*.o` (`find`), et elle fait les retouches de spec du
satellite (incohérences n° 4 et 5, corrigées dans le plan B).

---

## Incohérences relevées dans le plan B — CORRIGÉES dans le plan B (décisions du contrôleur, 29 octobre 2026)

(1) `#include <cstdint>` ajouté ; (2) le cas supprimé, le refus marqué « ⚠️ RETIRÉ PAR R5
(satellite) » ; (3) la promesse réécrite tâche par tâche ; (4) 17b après R6b, liste des orphelines et
retouches de spec du satellite ; (5) `find … -name '*.o'` avec garde de non-vacuité ; (6) la
troisième raison admise dans `ATTENTES.txt` ; (7) l'exclusion d'O6 par nom de fichier exact, liste
fermée. Le relevé d'origine :

1. **`casse.hpp` (10b, l.729-760) ne compile pas** : `enum class Casse : uint8_t` sans `<cstdint>`.
   Preuve : l'en-tête extrait tel quel dans `/var/tmp/regexp-plan/t/web/js/casse.hpp`, puis
   `g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -fsyntax-only` → « elaborated-type-specifier for
   a scoped enum must not use the 'class' keyword » à la ligne de `Casse` (`uint8_t` inconnu). Le
   satellite consomme cet en-tête (R3). (`native.hpp` de 11b et `number.hpp` de 10a, extraits de la
   même façon, compilent.)
2. **11e fige un refus temporaire par un cas** (`web_js_string_pattern_forms_are_refused_by_name`,
   l.2270-2274), contre sa propre contrainte globale (l.226-228 : « Un refus TEMPORAIRE (« ⚠️
   RETIRÉ PAR LA TÂCHE … ») n'a pas de cas »), et le refus lui-même n'est pas marqué « ⚠️ RETIRÉ
   PAR ». R5 retire les deux. (**Corrigée dans B** : 11e est désormais « sans cas » et le refus est
   marqué ; R5 ne retire plus que les deux natifs.)
3. **Le plan B promet un refus nommé qu'aucune tâche ne pose** (l.144-146 : « toute forme à motif
   (`/…/`, `new RegExp`, `match`, `search`, `replace` et `split` avec un motif) reçoit un refus
   nommé ») : `new RegExp` n'a que le `ReferenceError` générique, et `split`/`replace` convertiraient
   une RegExp en chaîne (décision n° 7). Sans conséquence tant qu'aucune RegExp n'existe ; R4b ferme
   la fenêtre.
4. **17b ignore le satellite** : l'étape 6 (l.3950-3952) écrit « ce qui reste en refus nommé
   (formes à motif : satellite) », et l'étape 4 (l.3940-3942) attend `canonicaliser` parmi les
   « neuves déclarées (doivent apparaître) » — sous l'entrelacement, R3 lui a donné son appelant.
5. **Les commandes `nm` de 17b** (étape 3, l.3927-3929) globent
   `build-release/CMakeFiles/sshos_core.dir/src/web/js/*.o` : non récursif, elles ne verraient pas
   `src/web/js/regex/*.o`.
6. **Le corpus test262 de 17a** n'a pas de raison admise pour « ES5.1 dit autre chose que l'édition
   que le fichier vérifie » (décision n° 12) — ce manque mordra aussi la phase B (attributs,
   `arguments`, ordre des clés).
7. **O6 (16, l.3797)** : « sauf `o6` et `fuzz` » ne dit pas si l'exclusion est par nom exact ou par
   sous-chaîne ; `tests/test_web_js_regex_fuzz.cpp` en dépend (décision n° 8 b).

---

## Global Constraints

**Toutes celles du plan B valent** (plan B, « Global Constraints » : namespace `sshos`, zéro
dépendance, `CMakeLists.txt` intouchable, tests à plat, aucun constructeur global, `[[nodiscard]]`,
noms interdits et noms neufs vérifiés **à la tâche qui les introduit**, orphelines déclarées,
discrimination par **retrait réel** et commit **avant** toute mutation, restauration par
`git checkout -- FICHIER` **puis** `touch FICHIER`, jamais de commande détachée, `/var/tmp` et jamais
`/tmp`, Release **et** Debug avant chaque commit, aucun natif n'appelle de JavaScript, `Interrupt&`
dans tous les natifs, ALLOUER D'ABORD ÉCRIRE ENSUITE, l'ordre des conversions est celui de la norme
ou c'est un habillage, un cas ne fige jamais l'absence d'une intégrée qu'une tâche ultérieure livre,
aucune souche, l'amorce ne lit aucun nom global). Neuves pour le satellite :

- **La feuille.** `src/web/js/regex/*` n'inclut, de `src/`, que `web/engine/interrupt.hpp`,
  `web/js/bornes.hpp`, `web/js/number.hpp` et `web/js/casse.hpp` (et ce qu'ils incluent :
  `web/js/case_table.hpp`). Vérifié par `python3 tools/couches.py --strict` (règle `_regex_interdit`
  et `EN_TETES`) **et** `python3 tools/hermeticite.py` (module `web/js/regex`, clôture transitive par
  `g++ -MM`). Rien de `web/js` hors de ces trois en-têtes, rien d'autre de `web/`. Les tests de la
  feuille n'incluent que `harness.hpp` et `web/js/js.hpp` (qui inclut `regex/regex.hpp`).
- **Un appariement est une fonction PURE** (§11.5) : `regex_search` n'écrit que dans son vecteur de
  captures, et seulement sur `Trouve`. Le natif qui l'appelle (`%RegexExecRaw`) n'écrit `lastIndex`
  qu'**après** l'appariement et **après** toutes ses allocations ; sur `Interrompu`, il rend
  `Completion::Kind::Interrupted` **sans rien avoir écrit**, et l'instruction `CallIntrinsic` se
  rejoue en entier.
- **Aucune récursion dans la machine de motifs** : pile explicite, une seule (§11.3). L'analyseur de
  motifs descend récursivement **sur les seuls groupes**, borné **à l'entrée** par
  `kMaxNestingDepth` ; alternatives, termes et classes sont lus par des boucles.
- **Trois bornes, trois refus NOMMÉS, jamais un « pas trouvé »** : `kMaxPatternBytes` (taille du
  motif, avant toute analyse) et `kMaxNestingDepth` (profondeur) → `SyntaxError` ;
  `kMaxBacktrackSteps` (pas) et `kMaxBacktrackDepth` (pile) → `Error` « expression régulière :
  budget de retour arrière épuisé » / « … : pile de retour arrière pleine ». Les quatre sont dans
  `bornes.hpp`, déclarées NON MESURÉES.
- **Aucun cas n'épuise le budget PAR DÉFAUT** (décision n° 5) : un cas qui vise le budget passe un
  budget réduit (paramètre de `regex_search`, ou `Vm::set_regex_step_budget_for_tests`).
- **La grammaire est celle d'ES5.1 §15.10.1 ÉTENDUE par l'annexe B d'ES2015 (B.1.4)**, décision du
  contrôleur (n° 9), licite par ES5.1 §16. Chaque point d'extension porte « ANNEXE B » en
  commentaire ; aucune autre extension sans décision écrite.
- **ES5.1, pas ES2015.** Là où une édition postérieure diffère (neuf endroits relevés dans les cas
  de R4a et R4b), le cas suit ES5.1 **et le dit en commentaire** : sinon le premier lecteur muni de
  Node le « corrigera ».
- **Noms neufs vérifiés** à la tâche qui les introduit :
  `grep -rnw NOM src/ | grep -v '^src/web/js/' | wc -l   # -> 0`. Les classes internes de la feuille
  sont dans un espace anonyme et portent des noms préfixés (`AnalyseMotif`, `MachineMotif`,
  `EntreePile`, `GenreEntree`) : `Analyse`, `Machine`, `Entree` existent ailleurs dans `src/`
  (mesuré : 1, 1 et 8 occurrences).

## Review Focus

Les entrées du brief (S9), chacune avec la tâche qui possède son cas :

1. **Un motif de 100 000 parenthèses** — refus nommé, jamais un plantage, y compris sous ASan `-O0`.
   ⚠️ refusé par la TAILLE ; la PROFONDEUR a son cas propre, sous la taille (décision n° 10 a). →
   **R1** (`web_js_regex_the_pattern_size_is_bounded_before_parsing`,
   `web_js_regex_the_group_depth_is_bounded`), **R4b** par `new RegExp` (`web_js_regexp_the_constructor_refuses_huge_and_deep_patterns_by_name`).
2. **`/(a*)*b/` sur 30 `a`** — la borne nommée, la main rendue. → **R2**
   (`web_js_regex_catastrophic_backtracking_hits_a_named_budget`), **R4b** jusqu'à l'`Error` visible
   (`web_js_regexp_catastrophic_backtracking_is_a_named_error`).
3. **`/[]/`, `/[^]/`, `[b-a]`** (D.2 m20) → **R1** et **R2**.
4. **`\b` dans une classe = U+0008** → **R1** (désassemblage) et **R2** (appariement).
5. **`/İ/i` et `/ß/i`** — Canonicalize ne replie ni vers l'ASCII (étape 5) ni vers une forme de
   plusieurs unités (étape 3) → **R3**.
6. **`lastIndex` défini en accesseur → `TypeError`** (§12.9) → **R4b**
   (`web_js_regexp_last_index_is_a_load_bearing_attribute`).
7. **`"aaa".replace(/a/g, function(){ … })` qui modifie `lastIndex` pendant le rappel** — tous les
   appariements d'abord, puis les rappels → **R5**
   (`web_js_regexp_replace_collects_every_match_before_calling_back`).
8. **`split` avec captures et limite** → **R5** (`web_js_regexp_split_splices_captures_and_honours_the_limit`).
9. **Un appariement interrompu rejoue depuis le même index** (§11.5, nom de cas imposé par la spec)
   → **R4b** (`web_js_regex_an_interrupted_match_restarts_from_the_same_index`).
10. **L'atomicité des anticipations** (`/(?=(a|ab))\1c/` → faux) et **le journal qui survit à la
    troncature** (`/(?:(?=(a))ax|a)/` → capture `undefined`) — les deux mutations éprouvées → **R2**.

## Carte des fichiers du satellite

```
src/web/js/bornes.hpp                 NEUF : kMaxNestingDepth (DÉPLACÉE), kMaxPatternBytes,
                                      kMaxBacktrackSteps, kMaxBacktrackDepth                       R1
src/web/js/ast_parser.hpp             (modifié) kMaxNestingDepth retirée, inclut bornes.hpp        R1
src/web/js/regex/regex.hpp            NEUF : RxOp, RxInstr, RxQuant, RegexProgram, regex_compile,
                                      regex_search, RegexStats, regex_disassemble_for_tests       R1
src/web/js/regex/regex.cpp            NEUF : octets(), le désassemblage                            R1
src/web/js/regex/regex_compile.cpp    NEUF : l'analyseur de motifs et l'émission                   R1, R3
src/web/js/regex/regex_exec.cpp       NEUF : la machine de retour arrière                          R2, R3
src/web/js/casse.hpp                  (10b) la mention d'orpheline de canonicaliser RETIRÉE         R3
src/web/js/js.hpp                     (modifié) bornes.hpp, regex/regex.hpp, regexp.hpp            R1, R4a
tools/couches.py                      (modifié) couche web/js/regex, _regex_interdit, témoins      R1
tools/hermeticite.py                  (modifié) module web/js/regex, garde des sous-répertoires    R1
src/web/js/value.hpp                  (modifié) CellKind::Regex                                    R4a
src/web/js/object.hpp/.cpp            (modifié) class Regex                                        R4a
src/web/js/heap.hpp/.cpp              (modifié) new_regex, new_regex_literal, new_chunk (6e param),
                                      detruire, tracer_enfants                                     R4a
src/web/js/chunk.hpp/.cpp             (modifié) Chunk::motifs ; désassembler NewRegex              R4a
src/web/js/opcode.hpp                 (modifié) NewRegex, EN FIN                                   R4a
src/web/js/compiler.cpp               (modifié) AstKind::Regex compilé ; le refus de compiler.cpp:450 RETIRÉ   R4a
src/web/js/regexp.hpp, regexp.cpp     NEUFS : regexp_instancier (la fabrique partagée)             R4a
src/web/js/vm.hpp/.cpp                (modifié) Intrinsics::regexp_proto, atomes, NewRegex,
                                      current_call_constructs, budget de motifs                    R4a, R4b
src/web/js/native.hpp                 (modifié) Porteur::RegExpProto, Verif::RegExp, natifs RegExp R4b, R5
src/web/js/natives_regexp.cpp         NEUF : toString, %IsRegExp, %IsConstructCall, %InstallRegExp,
                                      %RegexCreate, %RegexExecRaw (R4b), %RegexSearch, %SetLastIndex (R5)
src/web/js/natives_object.cpp         (modifié) Object.prototype.toString → "RegExp"               R4a
src/web/js/natives_intrinsics.cpp     (modifié) %ExpandReplacement : 5e argument (captures)        R5
src/web/js/natives_string.cpp         (modifié) les natifs match et search de 11e RETIRÉS          R5
src/web/js/builtins_boot.cpp          (modifié) RegExp, exec, test (R4b) ; match, search, replace,
                                      split à motif (R5)                                           R4b, R5
tests/test_web_js_regex.cpp           NEUF : la feuille seule                                      R1, R2, R3
tests/test_web_js_regexp.cpp          NEUF : l'objet RegExp et les formes à motif, par la Vm        R4a…R5
tests/test_web_js_regex_fuzz.cpp      NEUF : le fuzz                                               R6a
tests/test_web_js.cpp                 (modifié) le cas de refus du littéral RÉÉCRIT                R4a
tests/test_web_js_bench.cpp           (modifié) le banc de kMaxBacktrackSteps / kMaxBacktrackDepth R6b
tests/vectors/test262/                (modifié) la zone §15.10, REGLE.txt, ATTENTES.txt            R6b
tools/vecteurs.py                     (modifié) les zones RegExp de --test262                      R6b
```

---

### Task R1 : la grammaire et le compilateur de motifs, les deux bornes d'entrée, et la feuille gardée par ses deux outils

**Pourquoi d'abord** (§11.3, §25.2 bis R1) : il faut compiler un motif avant de l'apparier, et
« l'analyseur du motif, lui aussi, doit être borné — la première rédaction ne fermait que le côté
qui meurt EN SECOND ». Et l'outil **avant** le code qu'il garde (§25.2, tâche 1) : les deux outils
sont aveugles au sous-répertoire (décision n° 2 b, c), donc leurs règles et leurs témoins entrent
ici, rouges avant que le module n'existe.

**Files :**
- Create : `src/web/js/bornes.hpp`, `src/web/js/regex/regex.hpp`, `src/web/js/regex/regex.cpp`,
  `src/web/js/regex/regex_compile.cpp`, `tests/test_web_js_regex.cpp`
- Modify : `src/web/js/ast_parser.hpp` (retirer la définition de `kMaxNestingDepth`, ligne 22 ;
  inclure `web/js/bornes.hpp`), `src/web/js/js.hpp` (inclure `web/js/bornes.hpp` et
  `web/js/regex/regex.hpp`), `tools/couches.py`, `tools/hermeticite.py`

**Interfaces :**
- Consumes : `Interrupt` (`web/engine/interrupt.hpp`), `est_blanc` (`number.hpp`, plan B 10a).
- Produces (neuves) : `kMaxPatternBytes`, `kMaxBacktrackSteps`, `kMaxBacktrackDepth` (et
  `kMaxNestingDepth`, déplacée), `RegexFlag`, `RxOp`, `kRxOpCount`, `RxInstr`, `kRxInfini`,
  `RxQuant`, `RxPlage`, `RxClasse`, `RegexProgram`, `RegexCompil`, `regex_compile`, `RegexIssue`,
  `RegexStats`, `regex_search` (définie en R2), `regex_disassemble_for_tests`.

`src/web/js/bornes.hpp`, ENTIER :

```cpp
// src/web/js/bornes.hpp -- LES BORNES PARTAGÉES PAR L'ANALYSEUR DE SCRIPT, JSON ET
// LE MOTEUR DE MOTIFS (§5.5, §11.3, §11.4, §16.1 de la spec du J3). FEUILLE : <cstddef>,
// <cstdint>. Une seule définition : kMaxNestingDepth est « la MÊME » (§11.3) pour les
// trois, et la feuille web/js/regex ne peut pas inclure ast_parser.hpp.
#pragma once
#include <cstddef>
#include <cstdint>

namespace sshos::web::js {

// ⚠️ NON MESURÉE (§16.1). DÉPLACÉE d'ast_parser.hpp (satellite R1), valeur inchangée.
inline constexpr size_t kMaxNestingDepth = 256;
// ⚠️ NON MESURÉE (§16.1). En UNITÉS UTF-16 malgré le nom (celui de la spec, gardé).
// Vérifiée AVANT toute analyse : new RegExp(source) compile un motif construit à
// l'exécution, que kMaxScriptBytes ne borne pas (§11.3).
inline constexpr size_t kMaxPatternBytes = 64u * 1024u;
// ⚠️ NON MESURÉES (§16.1, « à fixer »). Valeurs PROPOSÉES par le plan du satellite,
// relevées au banc à sa tâche R6b (protocole du §16.2). Un PAS = une instruction de
// motif exécutée, une reprise sur retour arrière, ou une unité comparée par une
// rétro-référence ou une course à un caractère. La profondeur est en ENTRÉES de la
// pile de retour arrière (16 octets chacune) : sans elle, `/(a|b)*/` sur 8 Mi unités
// empilerait des centaines de Mio hors du plafond du tas.
inline constexpr uint64_t kMaxBacktrackSteps = 100'000'000;
inline constexpr size_t kMaxBacktrackDepth = size_t(1) << 20;

}  // namespace sshos::web::js
```

`src/web/js/regex/regex.hpp`, ENTIER (le contrat de la feuille ; R2 et R3 n'y changent rien) :

```cpp
// src/web/js/regex/regex.hpp -- LE SECOND MOTEUR (§11 de la spec du J3) : le
// compilateur de motifs (R1) et la machine de retour arrière (R2), la casse (R3).
//
// ⚠️ FEUILLE (§25.1) : n'inclut que la bibliothèque standard,
// web/engine/interrupt.hpp, web/js/bornes.hpp, web/js/number.hpp (est_blanc :
// UNE définition des blancs, celle de trim et de ToNumber) et web/js/casse.hpp
// (canonicaliser, R3). NI valeurs, NI tas, NI compilateur, NI machine : un motif
// et un sujet sont des std::u16string_view, une capture est une paire
// d'indices. La règle est MÉCANIQUE : couches.py (_regex_interdit, EN_TETES) et
// hermeticite.py (module web/js/regex), posées par la tâche R1.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "web/engine/interrupt.hpp"

namespace sshos::web::js {

// Les drapeaux d'ES5.1 (§15.10.4.1) -- et AUCUN autre : `u`, `y`, `s` sont des
// SyntaxError nommées (§11.2).
enum RegexFlag : uint8_t { kRegexGlobal = 1, kRegexIgnoreCase = 2, kRegexMultiline = 4 };

// LE JEU D'INSTRUCTIONS (§11.3, affiné par le plan du satellite : les quatre
// instructions de répétition partagent UN descripteur RxQuant -- min, max,
// gourmandise et test du vide de RepeatMatcher dépendent les uns des autres).
// ⚠️ LISTE CLOSE : le switch de la machine est exhaustif (-Wswitch -Werror), et
// le cas web_js_regex_every_instruction_is_reached dit si chacune est ATTEINTE.
enum class RxOp : uint8_t {
  Char,         // a = unité
  CharCI,       // a = Canonicalize(unité) (R3) ; compare Canonicalize(sujet[e])
  Any,          // `.` : tout sauf LineTerminator (le drapeau i n'y change rien)
  Class,        // a = indice dans classes ; b = 1 si inversée ([^…])
  Bol,          // ^ (Multiline : drapeaux du programme)
  Eol,          // $
  WordB,        // \b
  NotWordB,     // \B
  Backref,      // a = n, 1 <= n <= captures
  Split,        // essaie pc + 1, POUSSE pc + b
  Jump,         // pc + b
  Save,         // a = case (2n : début, 2n+1 : fin)
  RepeatInit,   // a = quantificateur : compteur <- 0
  RepeatStart,  // a ; b = vers la sortie. Décide : sortir, entrer, ou les deux dans l'ordre de gourmandise
  RepeatEnter,  // a : position de l'itération <- pos ; captures de l'atome remises à undefined
  RepeatEnd,    // a ; b = vers le RepeatStart (négatif) : test du vide, compteur + 1, boucle
  RepeatChar,   // a : course sur l'atome À UN CARACTÈRE qui suit (Char/CharCI/Any/Class) ; sortie pc + 2
  LookStart,    // a = 1 : (?=…), 0 : (?!…) ; b = vers ce qui suit le LookEnd
  LookEnd,
  Match,
  kCount
};
inline constexpr size_t kRxOpCount = static_cast<size_t>(RxOp::kCount);

// ⚠️ LES SAUTS SONT RELATIFS (b, signé) : un quantificateur n'est connu
// qu'APRÈS son atome, et le compilateur INSÈRE son préfixe devant l'atome déjà
// émis -- des cibles absolues seraient toutes à reloger, des relatives ne
// bougent pas (l'atome se décale d'un bloc, ses cibles avec lui).
struct RxInstr {
  RxOp op = RxOp::Match;
  uint32_t a = 0;
  int32_t b = 0;
};

inline constexpr uint32_t kRxInfini = 0xFFFFFFFFu;   // max d'un `*`, `+`, `{n,}`

// UN QUANTIFICATEUR (ES5.1 §15.10.2.5, RepeatMatcher). Les registres sont des
// indices dans les registres de la machine ; les cases [cap_debut, cap_fin) sont
// celles des parenthèses capturantes de l'ATOME (parenIndex, parenCount).
struct RxQuant {
  uint32_t min = 0;
  uint32_t max = kRxInfini;
  bool gourmand = true;
  uint32_t compteur = 0;     // registre : itérations faites
  uint32_t position = 0;     // registre : position au début de l'itération en cours
  uint32_t cap_debut = 0;
  uint32_t cap_fin = 0;
};

struct RxPlage { char16_t debut; char16_t fin; };   // bornes comprises
// plages[premiere, premiere + n) : TRIÉES, DISJOINTES, FUSIONNÉES (une classe
// est un ENSEMBLE : l'ordre de ses membres n'a aucun effet -- D.2 m20).
struct RxClasse { uint32_t premiere = 0; uint32_t n = 0; };

// LE PROGRAMME COMPILÉ. Une valeur C++ PURE, sans cellule : la cellule Regex
// (R4) le possède ou l'emprunte au Chunk d'un littéral, et le tas le CHARGE à
// octets(). Immuable après regex_compile().
struct RegexProgram {
  std::vector<RxInstr> code;
  std::vector<RxQuant> quants;
  std::vector<RxPlage> plages;
  std::vector<RxClasse> classes;
  // S de §15.10.4.1 : le motif, `/` et fins de ligne ÉCHAPPÉS, "(?:)" pour le
  // vide -- la valeur de la propriété `source` (R4).
  std::u16string source;
  uint32_t captures = 0;     // NcapturingParens (§15.10.2.1)
  uint32_t registres = 0;
  uint8_t drapeaux = 0;      // RegexFlag
  [[nodiscard]] size_t octets() const;
};

enum class RegexCompil : uint8_t { Ok, Syntaxe, Interrompue };

// ⚠️ ORPHELINES DÉCLARÉES (regex_compile, regex_search) : leurs appelants de
// production sont le compilateur de scripts (les littéraux, satellite R4a) et
// les intrinsèques %RegexCreate / %RegexExecRaw (R4b) ; retirer chaque mention
// à l'arrivée de son appelant. D'ici là, seuls les tests.

// COMPILE `motif` avec `drapeaux` (ES5.1 §15.10.1, §15.10.4.1). Syntaxe : `erreur`
// porte le message NOMMÉ (il devient le message d'une SyntaxError). ⚠️ DANS CET
// ORDRE : la taille (kMaxPatternBytes) AVANT toute analyse ; les drapeaux ; puis
// l'analyse, dont la profondeur de groupes est bornée par kMaxNestingDepth
// (la descente récursive est bornée À L'ENTRÉE, jamais par la pile C++).
// `in.poll()` à chaque unité lue (§15.1, boucle n° 4) : Interrompue n'a rien écrit
// d'utile dans `out` (la compilation n'est pas reprenable, elle se REJOUE).
[[nodiscard]] RegexCompil regex_compile(std::u16string_view motif, std::u16string_view drapeaux,
                                        Interrupt& in, RegexProgram& out, std::u16string& erreur);

enum class RegexIssue : uint8_t { Trouve, PasTrouve, Interrompu, BudgetEpuise, PilePleine };

// La couverture des instructions (l'O6 du satellite) : nullptr en production.
struct RegexStats {
  std::array<uint64_t, kRxOpCount> ops{};
  uint64_t pas = 0;
  size_t pile_max = 0;
};

// LA RECHERCHE : la PREMIÈRE position i de [depuis, jusqu_a] (bornes COMPRISES,
// jusqu_a <= sujet.size()) où [[Match]](sujet, i) réussit -- la boucle des
// étapes 9-10 de §15.10.6.2 (exec), de SplitMatch (§15.5.4.14, avec jusqu_a = i
// pour un essai ancré) et de search (§15.5.4.12). Trouve : `captures` reçoit
// 2 * (captures + 1) entrées (-1 = undefined), [0] = i, [1] = endIndex.
// ⚠️ UNE FONCTION PURE de (programme, sujet, bornes) : elle n'écrit NULLE PART
// ailleurs que dans `captures`, et seulement sur Trouve. C'est ce qui rend
// l'abandon-et-rejeu SÛR (§11.5) : Interrompu se rejoue depuis le début.
// `budget` : kMaxBacktrackSteps en production, PARTAGÉ par toutes les positions
// essayées (un appel = un appariement, §11.4). BudgetEpuise et PilePleine sont
// des refus NOMMÉS chez l'appelant (§20.1 n° 2), jamais un « pas trouvé ».
[[nodiscard]] RegexIssue regex_search(const RegexProgram& p, std::u16string_view sujet, size_t depuis,
                                      size_t jusqu_a, Interrupt& in, uint64_t budget,
                                      std::vector<int32_t>& captures, RegexStats* stats = nullptr);

// Une instruction par ligne : « Nom », « Nom a » ou « Nom a b » ; une classe
// s'écrit « Class [a-c,x] » ou « Class ^[…] », un quantificateur
// « RepeatStart q0{1,inf} » / « {0,3}? ».
[[nodiscard]] std::string regex_disassemble_for_tests(const RegexProgram& p);

}  // namespace sshos::web::js
```

- [ ] **Step 1 : les témoins des deux outils, AVANT le module** (§18.4 : « chaque règle neuve gagne
  son témoin — et le témoin doit passer par le code qu'il prouve »).

  `tools/couches.py`, `essai()` — ajouter aux **positifs** :

```python
        # SATELLITE R1 : web/js/regex est une FEUILLE (§25.1). Elle n'inclut, de
        # web/js, que bornes.hpp, number.hpp et casse.hpp -- jamais la machine.
        ("src/web/js/regex/faux.cpp", "web/js/regex", "web/js", "web/js/vm.hpp",
         "en-tete hors table (R-C1)"),
        ("src/web/js/regex/faux.cpp", "web/js/regex", "web/dom", "web/dom/document.hpp",
         "arete interdite"),
        # ... et elle n'est incluse QUE par web/js (le pont passe par web/js/js.hpp).
        ("src/web/bind/faux.cpp", "web/bind", "web/js/regex", "web/js/regex/regex.hpp",
         "arete interdite"),
```

  aux **négatifs** :

```python
        ("src/web/js/regex/vrai.cpp", "web/js/regex", "web/js", "web/js/casse.hpp"),
        ("src/web/js/regex/vrai.cpp", "web/js/regex", "web/js", "web/js/bornes.hpp"),
        ("src/web/js/regex/vrai.cpp", "web/js/regex", "web/engine", "web/engine/interrupt.hpp"),
        ("src/web/js/vrai.cpp", "web/js", "web/js/regex", "web/js/regex/regex.hpp"),
```

  et à `essai_disque()` — le témoin qui **traverse `scan()`**, seul capable de prouver le correctif de
  `couche()` (un tuple en mémoire porte déjà sa couche) :

```python
        os.makedirs(os.path.join(racine, "src/web/js/regex"))
        with open(os.path.join(racine, "src/web/js/regex/faux.cpp"), "w") as f:
            f.write('#include "web/js/heap.hpp"\n')
        # ... et dans `attendus` :
        attendus = {"web/js/faux.cpp", "tests/test_web_js_faux.cpp", "web/js/regex/faux.cpp"}
```

  `tools/hermeticite.py`, `essai()` — créer `src/web/js/regex/` dans l'arbre-témoin, un fichier vide
  `src/web/js/heap.hpp` et `src/web/js/casse.hpp`, puis `src/web/js/regex/c.cpp`
  (`#include "web/js/heap.hpp"`, doit ressortir) et `src/web/js/regex/d.cpp`
  (`#include "web/js/casse.hpp"`, doit passer) ; exiger `verifier(racine, "web/js/regex") == 1`,
  `"c.cpp atteint"` dans la sortie et `"d.cpp atteint"` absent. Et la garde des sous-répertoires :
  un `src/web/js/autre/e.cpp` doit faire rendre `main()` ≠ 0 en nommant `src/web/js/autre`.

- [ ] **Step 2 : rouge.** `python3 tools/couches.py --essai` → **non nul** (les positifs `web/js/regex`
  ne ressortent pas : aucune règle ; le témoin sur disque non plus : `couche()` le range dans
  `web/js` et `scan()` le jette). `python3 tools/hermeticite.py --essai` → **non nul** (`KeyError`
  sur `AUTORISE["web/js/regex"]`, ou rc ≠ 1 : le dire). Recopier les deux sorties au rapport.
- [ ] **Step 3 : les deux outils.**
  `tools/couches.py` :

```python
def couche(chemin_relatif):
    ...  # docstring inchangée, plus : « et web/js/regex, la FEUILLE du satellite (trois segments) »
    parts = chemin_relatif.split("/")
    # ⚠️ AVANT la règle des deux segments : sinon web/js/regex/x.cpp tombe dans
    # "web/js", et scan() JETTE ses arêtes vers web/js (même couche) -- la feuille
    # pourrait inclure la machine sans que rien ne sonne (mesuré au satellite R1).
    if len(parts) > 2 and parts[0] == "web" and parts[1] == "js" and parts[2] == "regex":
        return "web/js/regex"
    if parts[0] == "web" and len(parts) > 1:
        return "web/" + parts[1]
    ...


def _js_interdit(a, b):
    """…(inchangée), plus : web/js a le droit d'inclure sa feuille web/js/regex ;
    la feuille n'est pas « web/js » pour la seconde clause, elle a sa règle."""
    if a == "web/js" and b.startswith("web/") and b not in ("web/engine", "web/js/regex"):
        return True
    return b == "web/js" and a not in ("web/bind", "web/js/regex") and not a.startswith("tests/")


def _regex_interdit(a, b):
    """§25.1 : web/js/regex est une FEUILLE -- de web/, elle ne voit que trois
    en-têtes de web/js et interrupt.hpp (EN_TETES) ; et seul web/js l'inclut
    (web/bind passe par la façade, les tests aussi : _test_js_interdit)."""
    if a == "web/js/regex" and b.startswith("web/") and b not in ("web/js", "web/engine"):
        return True
    return b == "web/js/regex" and a != "web/js"


EN_TETES[("web/js/regex", "web/js")] = {"web/js/bornes.hpp", "web/js/number.hpp", "web/js/casse.hpp"}
EN_TETES[("web/js/regex", "web/engine")] = {"web/engine/interrupt.hpp"}
```

  et `_regex_interdit(a, b)` rejoint la ligne des règles du J3 dans `refus()` (à côté de
  `_js_interdit`). `_daemon_interdit` couvre déjà `web/js/regex` (`a.startswith("web/")`).
  `tools/hermeticite.py` :

```python
AUTORISE = {
    "web/js": [r"^src/web/js/", r"^src/web/engine/interrupt\.hpp$"],
    # SATELLITE R1 : la FEUILLE. Une liste d'inclusion ancrée, fichier par fichier.
    "web/js/regex": [r"^src/web/js/regex/", r"^src/web/js/bornes\.hpp$", r"^src/web/js/number\.hpp$",
                     r"^src/web/js/casse\.hpp$", r"^src/web/js/case_table\.hpp$",
                     r"^src/web/engine/interrupt\.hpp$"],
    "web/bind": [...],   # inchangée
}


def sous_modules_non_declares(racine):
    """⚠️ verifier() globe src/<module>/*.cpp NON récursivement : un .cpp d'un
    sous-répertoire n'était mesuré par RIEN (satellite R1). Tout sous-répertoire
    de web/js ou web/bind qui porte un .cpp doit être un module de AUTORISE."""
    out = []
    for m in ("web/js", "web/bind"):
        for d in sorted(glob.glob(os.path.join(racine, "src", m, "*", ""))):
            rel = os.path.relpath(d, os.path.join(racine, "src")).replace(os.sep, "/").rstrip("/")
            if glob.glob(os.path.join(d, "*.cpp")) and rel not in AUTORISE:
                out.append(rel)
    return out
```

  `main()` : avant de mesurer, `orphelins = sous_modules_non_declares(a.racine)` ; pour chacun,
  `print("NON MESURE : src/%s porte des .cpp sans module dans AUTORISE" % o)` et rendre **1**. ⚠️ La
  liste des modules mesurés par défaut (`m for m in sorted(AUTORISE) if glob(...)`) prend
  `web/js/regex` d'elle-même dès qu'il a un `.cpp`.
- [ ] **Step 4 : vert des outils.** `--essai` des deux → rc=0 ; `couches.py --strict` et
  `hermeticite.py` sur le vrai arbre → rc=0 (la feuille n'existe pas encore : `web/js/regex` n'est
  pas mesuré, et le dire). **Commit** :
  `tools: la feuille web/js/regex gardee par couches.py et hermeticite.py, temoins rouge-puis-vert`.
- [ ] **Step 5 : les cas de la feuille** (`tests/test_web_js_regex.cpp`, fichier neuf ; R2 et R3 y
  ajoutent les leurs) :

```cpp
// LE MOTEUR DE MOTIFS, SEUL (satellite RegExp, tâches R1 à R3 ; §11 de la spec).
// La feuille web/js/regex se teste SANS machine, SANS tas, SANS Vm : un motif et
// un sujet sont des chaînes. N'inclut que harness.hpp et web/js/js.hpp.
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>
#include "harness.hpp"
#include "web/js/js.hpp"

using namespace sshos::web;
using namespace sshos::web::js;

namespace {

std::string u8(std::u16string_view s) {
  std::string r;
  for (char16_t c : s) {
    if (c >= 0x20 && c < 0x7F) { r += static_cast<char>(c); continue; }
    char b[8];
    std::snprintf(b, sizeof b, "\\u%04x", static_cast<unsigned>(c));
    r += b;
  }
  return r;
}

// UTF-8 (BMP) : les messages d'erreur, accentués.
std::string utf8(std::u16string_view s) {
  std::string r;
  for (char16_t c : s) {
    if (c < 0x80) r += static_cast<char>(c);
    else if (c < 0x800) { r += static_cast<char>(0xC0 | (c >> 6)); r += static_cast<char>(0x80 | (c & 0x3F)); }
    else { r += static_cast<char>(0xE0 | (c >> 12)); r += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
           r += static_cast<char>(0x80 | (c & 0x3F)); }
  }
  return r;
}

// "OK", "SyntaxError: <message>" ou "INTERROMPUE".
std::string compile_txt(std::u16string_view motif, std::u16string_view drapeaux = u"") {
  Interrupt in;
  RegexProgram p;
  std::u16string err;
  switch (regex_compile(motif, drapeaux, in, p, err)) {
    case RegexCompil::Ok: return "OK";
    case RegexCompil::Syntaxe: return "SyntaxError: " + utf8(err);
    case RegexCompil::Interrompue: return "INTERROMPUE";
  }
  return "?";
}

std::string dis(std::u16string_view motif, std::u16string_view drapeaux = u"") {
  Interrupt in;
  RegexProgram p;
  std::u16string err;
  if (regex_compile(motif, drapeaux, in, p, err) != RegexCompil::Ok) return "SyntaxError: " + utf8(err);
  return regex_disassemble_for_tests(p);
}

}  // namespace

// ---------------------------------------------------------------- R1 : la grammaire

TEST(web_js_regex_compiles_the_es51_grammar) {
  for (const char16_t* m : {u"a|ab", u"((a)|(ab))((c)|(bc))", u"a[a-z]{2,4}?", u"(?:x)(?=y)(?!z)", u"^a$", u"\\bx\\B",
                            u"\\d\\D\\s\\S\\w\\W", u"\\f\\n\\r\\t\\v\\0\\cJ\\x41\\u0042", u"\\/\\.\\*\\+\\?\\(\\)\\[\\]\\{\\}\\|\\^\\-",
                            u"[]", u"[^]", u"[\\b]", u"[-a]", u"[a-]", u"[a-c-e]", u"[\\d-]", u"a{0}", u"a{2,}", u"a{2,3}?",
                            u"\\1(a)", u"(a)\\1", u"", u"a||b", u"(?:)", u"a{99999999999}"})
    if (compile_txt(m) != "OK") {
      std::printf("    refusé à tort : %s -> %s\n", u8(m).c_str(), compile_txt(m).c_str());
      CHECK(false);
    }
}

// LES EXTENSIONS DE L'ANNEXE B (ES2015 B.1.4), LICITES par ES5.1 §16 (décision
// du contrôleur) : les 13 motifs que la grammaire stricte refusait et que les
// navigateurs acceptent, et leur sens -- lu sur le programme.
TEST(web_js_regex_accepts_the_annex_b_extensions) {
  for (const char16_t* m : {u"(?=a)*", u"[\\1]", u"[\\B]", u"\\$", u"\\01", u"\\2(a)", u"\\c", u"\\k", u"\\u12",
                            u"\\x4", u"]", u"a{", u"{", u"}", u"a{,2}", u"a{1", u"\\8", u"\\_", u"\\a", u"[\\d-z]",
                            u"[a-\\w]", u"(?!a){2}", u"\\c1", u"[\\c_]", u"(a)\\2"})
    if (compile_txt(m) != "OK") {
      std::printf("    refusé à tort : %s -> %s\n", u8(m).c_str(), compile_txt(m).c_str());
      CHECK(false);
    }
  CHECK_EQ(dis(u"\\$"), std::string("0 Char $\n1 Match\n"));                      // IdentityEscape : tout sauf `c`
  CHECK_EQ(dis(u"\\2(a)"), std::string("0 Char \\u0002\n1 Save 2\n2 Char a\n3 Save 3\n4 Match\n"));   // UN groupe : octal
  CHECK_EQ(dis(u"\\08"), std::string("0 Char \\u0000\n1 Char 8\n2 Match\n"));
  CHECK_EQ(dis(u"\\8"), std::string("0 Char 8\n1 Match\n"));
  CHECK_EQ(dis(u"[\\1\\B]"), std::string("0 Class [\\u0001B]\n1 Match\n"));          // dans une classe : jamais une rétro-référence
  CHECK_EQ(dis(u"[\\d-z]"), std::string("0 Class [\\u002D0-9z]\n1 Match\n"));          // ensemble - caractère : l'UNION et `-`
  CHECK_EQ(dis(u"\\c"), std::string("0 Char \\u005C\n1 Char c\n2 Match\n"));          // `\c` sans lettre : un `\` littéral
  CHECK_EQ(dis(u"\\x4"), std::string("0 Char x\n1 Char 4\n2 Match\n"));
  CHECK_EQ(dis(u"a{,2}"), std::string("0 Char a\n1 Char {\n2 Char ,\n3 Char 2\n4 Char }\n5 Match\n"));
  CHECK_EQ(dis(u"]}"), std::string("0 Char \\u005D\n1 Char }\n2 Match\n"));
}

// Ce que MÊME l'annexe B refuse : chacun est une SyntaxError NOMMÉE -- jamais un
// plantage, jamais un motif « au mieux ».
TEST(web_js_regex_refuses_by_name_what_even_annex_b_refuses) {
  for (const char16_t* m : {u"(", u")", u"a)", u"[", u"[a", u"*", u"+a", u"?", u"a**", u"a+*", u"^*", u"$+",
                            u"\\b*", u"(?<a)", u"(?a)", u"\\", u"a{2,1}", u"[b-a]", u"{2}", u"a{1}{2}"})
    if (compile_txt(m).rfind("SyntaxError: ", 0) != 0) {
      std::printf("    accepté à tort : %s\n", utf8(m).c_str());
      CHECK(false);
    }
  CHECK_EQ(compile_txt(u"a{2,1}"), std::string("SyntaxError: quantificateur à l'envers ({n,m} avec m < n) (position 6)"));
  CHECK_EQ(compile_txt(u"[b-a]"), std::string("SyntaxError: plage de classe à l'envers (position 4)"));
  CHECK_EQ(compile_txt(u"{2}"), std::string("SyntaxError: quantificateur sans rien à répéter (position 0)"));
}

// (Le nom ne dit rien de `i` : refusé en R1, accepté dès R3 -- ce cas n'assère
// rien sur lui, il ne fige donc aucun refus temporaire.)
TEST(web_js_regex_unknown_or_repeated_flags_are_refused_by_name) {
  CHECK_EQ(compile_txt(u"a", u"gm"), std::string("OK"));
  CHECK_EQ(compile_txt(u"a", u"u"), std::string("SyntaxError: drapeau inconnu `u`"));
  CHECK_EQ(compile_txt(u"a", u"y").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(compile_txt(u"a", u"s").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(compile_txt(u"a", u"gg"), std::string("SyntaxError: drapeau `g` répété"));
}

// D.2 m20 : ClassEscape n'est PAS AtomEscape, et une classe est un ENSEMBLE.
TEST(web_js_regex_a_class_is_a_set_and_its_escapes_are_class_escapes) {
  CHECK_EQ(dis(u"[\\b]"), std::string("0 Class [\\u0008]\n1 Match\n"));
  CHECK_EQ(dis(u"\\b"), std::string("0 WordB\n1 Match\n"));
  CHECK_EQ(dis(u"[]"), std::string("0 Class []\n1 Match\n"));
  CHECK_EQ(dis(u"[^]"), std::string("0 Class ^[]\n1 Match\n"));
  CHECK_EQ(dis(u"[c-ea-bx]"), dis(u"[xa-e]"));          // l'ordre des membres n'a aucun effet
  CHECK_EQ(dis(u"[\\d_x-z]"), std::string("0 Class [0-9_x-z]\n1 Match\n"));
}

TEST(web_js_regex_the_program_has_the_documented_shape) {
  CHECK_EQ(dis(u"a|b|c"), std::string("0 Split 3\n1 Char a\n2 Jump 7\n3 Split 6\n4 Char b\n5 Jump 7\n6 Char c\n7 Match\n"));
  CHECK_EQ(dis(u"(ab){2,}?"),
           std::string("0 RepeatInit q0{2,inf}?\n1 RepeatStart q0{2,inf}? 8\n2 RepeatEnter q0{2,inf}?\n3 Save 2\n4 Char a\n"
                       "5 Char b\n6 Save 3\n7 RepeatEnd q0{2,inf}? 1\n8 Match\n"));
  CHECK_EQ(dis(u"(?=(a))\\1"), std::string("0 LookStart = 5\n1 Save 2\n2 Char a\n3 Save 3\n4 LookEnd\n5 Backref 1\n6 Match\n"));
  CHECK_EQ(dis(u"(?!a)b"), std::string("0 LookStart ! 3\n1 Char a\n2 LookEnd\n3 Char b\n4 Match\n"));
  CHECK_EQ(dis(u"^.+?$"), std::string("0 Bol\n1 RepeatChar q0{1,inf}?\n2 Any\n3 Eol\n4 Match\n"));
}

// §11.3 : {n,m} N'EST PAS DÉPLIÉ -- le programme reste en O(taille du motif).
TEST(web_js_regex_a_bounded_quantifier_is_not_unfolded) {
  CHECK_EQ(dis(u"a{1,1000000}"), std::string("0 RepeatChar q0{1,1000000}\n1 Char a\n2 Match\n"));
  Interrupt in;
  RegexProgram p;
  std::u16string err;
  REQUIRE(regex_compile(u"(ab|c){2,1000000}", u"", in, p, err) == RegexCompil::Ok);
  CHECK(p.code.size() < 16);
  CHECK(p.octets() < 4096);
}

// §11.3 : LA TAILLE AVANT TOUTE ANALYSE. ⚠️ 100 000 `(` sont refusées par la
// TAILLE, pas par la profondeur : le cas de la spec ne prouve PAS la seconde
// borne -- d'où le cas suivant, sous la taille.
TEST(web_js_regex_the_pattern_size_is_bounded_before_parsing) {
  CHECK_EQ(compile_txt(std::u16string(kMaxPatternBytes, u'a')), std::string("OK"));
  CHECK_EQ(compile_txt(std::u16string(kMaxPatternBytes + 1, u'a')), std::string("SyntaxError: motif trop long (65536 unités au plus)"));
  CHECK_EQ(compile_txt(std::u16string(100000, u'(')), std::string("SyntaxError: motif trop long (65536 unités au plus)"));
}

// §11.3 : LA PROFONDEUR, la MÊME borne que l'analyseur de script (kMaxNestingDepth).
// Sous ASan Debug, 256 niveaux de descente tiennent ; 60 000 `(` (sous la taille)
// sont refusés au 257e -- jamais un SIGSEGV.
TEST(web_js_regex_the_group_depth_is_bounded) {
  const std::u16string ok = std::u16string(kMaxNestingDepth, u'(') + u"a" + std::u16string(kMaxNestingDepth, u')');
  CHECK_EQ(compile_txt(ok), std::string("OK"));
  const std::u16string trop = std::u16string(kMaxNestingDepth + 1, u'(') + u"a" + std::u16string(kMaxNestingDepth + 1, u')');
  CHECK_EQ(compile_txt(trop), std::string("SyntaxError: imbrication de groupes trop profonde (256 niveaux au plus) (position 256)"));
  CHECK_EQ(compile_txt(std::u16string(60000, u'(')).rfind("SyntaxError: imbrication", 0), 0u);
  std::u16string mele;
  for (int i = 0; i < 100; ++i) mele += u"(?:(?=(";
  CHECK_EQ(compile_txt(mele).rfind("SyntaxError: imbrication", 0), 0u);   // 300 niveaux, de trois sortes
}

TEST(web_js_regex_the_source_escapes_slashes_and_line_terminators) {
  auto src = [](std::u16string_view m) {
    Interrupt in; RegexProgram p; std::u16string e;
    return regex_compile(m, u"", in, p, e) == RegexCompil::Ok ? u8(p.source) : "ERREUR";
  };
  CHECK_EQ(src(u""), std::string("(?:)"));
  CHECK_EQ(src(u"/"), std::string("\\/"));
  CHECK_EQ(src(u"a\\/b"), std::string("a\\/b"));
  CHECK_EQ(src(u"[/]"), std::string("[/]"));
  CHECK_EQ(src(u"a\nb"), std::string("a\\nb"));
  CHECK_EQ(src(u"a\\\nb"), std::string("a\\nb"));
}

TEST(web_js_regex_compilation_yields_to_a_stop) {
  int appels = 0;
  Interrupt in([&] { return ++appels == 2; });
  RegexProgram p;
  std::u16string err;
  CHECK(regex_compile(std::u16string(60000, u'a'), u"", in, p, err) == RegexCompil::Interrompue);
  CHECK(appels >= 2);
}
```

  (Les extensions de l'annexe B — décision n° 9 — ont leur cas propre ; les attendus de désassemblage
  et d'appariement ont été rejoués contre le code ci-dessous, et les appariements contre Node.)
- [ ] **Step 6 : rouge** (la compilation échoue : `regex.hpp` n'existe pas — c'est le rouge).
- [ ] **Step 7 : implémenter.** `bornes.hpp` ; `ast_parser.hpp` : retirer
  `inline constexpr size_t kMaxNestingDepth = 256;` (l.22) et inclure `web/js/bornes.hpp` — la suite
  de la phase A doit rester verte **sans autre changement** (c'est la preuve que la constante est la
  même) ; `regex.hpp` ; puis `regex.cpp` et `regex_compile.cpp`, ENTIERS — chaque piège y est
  commenté (la taille AVANT l'analyse ; la profondeur vérifiée AVANT de descendre ; les sauts
  RELATIFS et l'insertion du préfixe d'un quantificateur DEVANT son atome ; les groupes
  COMPTÉS AVANT l'analyse — une rétro-référence hors plage est, par l'annexe B, un échappement octal
  ou d'identité ; chaque extension de l'annexe B marquée « ANNEXE B », citant ES5.1 §16 ; `ClassEscape` distinct d'`AtomEscape` ; la classe triée et fusionnée ; `\s` par
  `est_blanc` ; la saturation des `{n,m}` ; le refus temporaire du drapeau `i`) :

```cpp
// src/web/js/regex/regex.cpp -- LA COMPTABILITÉ ET LE DÉSASSEMBLAGE DU PROGRAMME (tâche R1).
#include <cstdio>
#include <iterator>
#include <string>
#include "web/js/regex/regex.hpp"

namespace sshos::web::js {
namespace {

constexpr const char* kNoms[] = {
  "Char", "CharCI", "Any", "Class", "Bol", "Eol", "WordB", "NotWordB", "Backref", "Split", "Jump", "Save",
  "RepeatInit", "RepeatStart", "RepeatEnter", "RepeatEnd", "RepeatChar", "LookStart", "LookEnd", "Match",
};
static_assert(std::size(kNoms) == kRxOpCount, "une instruction sans son nom NE COMPILE PAS");

std::string unite(char16_t c) {
  if (c >= 0x21 && c < 0x7F && c != u'\\' && c != u']' && c != u'-' && c != u'^') return std::string(1, static_cast<char>(c));
  char b[8];
  std::snprintf(b, sizeof b, "\\u%04X", static_cast<unsigned>(c));
  return b;
}

std::string quant(const RxQuant& q, uint32_t iq) {
  std::string s = "q" + std::to_string(iq) + "{" + std::to_string(q.min) + "," +
                  (q.max == kRxInfini ? std::string("inf") : std::to_string(q.max)) + "}";
  return q.gourmand ? s : s + "?";
}

}  // namespace

size_t RegexProgram::octets() const {
  return sizeof(RegexProgram) + code.capacity() * sizeof(RxInstr) + quants.capacity() * sizeof(RxQuant) +
         plages.capacity() * sizeof(RxPlage) + classes.capacity() * sizeof(RxClasse) +
         source.capacity() * sizeof(char16_t);
}

std::string regex_disassemble_for_tests(const RegexProgram& p) {
  std::string out;
  for (uint32_t pc = 0; pc < p.code.size(); ++pc) {
    const RxInstr& i = p.code[pc];
    std::string l = kNoms[static_cast<size_t>(i.op)];
    const uint32_t cible = pc + static_cast<uint32_t>(i.b);
    switch (i.op) {
      case RxOp::Char: case RxOp::CharCI: l += " " + unite(static_cast<char16_t>(i.a)); break;
      case RxOp::Class: {
        const RxClasse& k = p.classes[i.a];
        l += i.b ? " ^[" : " [";
        for (uint32_t r = k.premiere; r < k.premiere + k.n; ++r) {
          l += unite(p.plages[r].debut);
          if (p.plages[r].fin != p.plages[r].debut) l += "-" + unite(p.plages[r].fin);
        }
        l += "]";
        break;
      }
      case RxOp::Backref: case RxOp::Save: l += " " + std::to_string(i.a); break;
      case RxOp::Split: case RxOp::Jump: l += " " + std::to_string(cible); break;
      case RxOp::RepeatInit: case RxOp::RepeatEnter: case RxOp::RepeatChar: l += " " + quant(p.quants[i.a], i.a); break;
      case RxOp::RepeatStart: case RxOp::RepeatEnd: l += " " + quant(p.quants[i.a], i.a) + " " + std::to_string(cible); break;
      case RxOp::LookStart: l += std::string(i.a ? " = " : " ! ") + std::to_string(cible); break;
      default: break;
    }
    out += std::to_string(pc) + " " + l + "\n";
  }
  return out;
}

}  // namespace sshos::web::js
```

```cpp
// src/web/js/regex/regex_compile.cpp -- DU MOTIF AU PROGRAMME (§11.2-§11.3, tâche R1).
// Descente RÉCURSIVE sur les seuls groupes, bornée À L'ENTRÉE par kMaxNestingDepth ;
// tout le reste (alternatives, termes, classes) est lu par des BOUCLES.
#include <algorithm>
#include <string>
#include "web/js/bornes.hpp"
#include "web/js/number.hpp"
#include "web/js/regex/regex.hpp"

namespace sshos::web::js {
namespace {

std::u16string ascii16(const std::string& s) { return std::u16string(s.begin(), s.end()); }
bool est_chiffre(int c) { return c >= u'0' && c <= u'9'; }
int valeur_hexa(int c) {
  if (c >= u'0' && c <= u'9') return c - u'0';
  if (c >= u'a' && c <= u'f') return c - u'a' + 10;
  if (c >= u'A' && c <= u'F') return c - u'A' + 10;
  return -1;
}

// Les ensembles des échappements de classe (§15.10.2.12), en plages triées.
void plages_de(char16_t e, std::vector<RxPlage>& out) {
  std::vector<RxPlage> base;
  const char16_t m = static_cast<char16_t>(e | 0x20);   // d, s, w
  if (m == u'd') base = {{u'0', u'9'}};
  else if (m == u'w') base = {{u'0', u'9'}, {u'A', u'Z'}, {u'_', u'_'}, {u'a', u'z'}};
  else {
    // \s : WhiteSpace ∪ LineTerminator -- est_blanc() de number.hpp, la MÊME
    // définition que trim() et ToNumber (une seule liste dans le moteur).
    for (uint32_t c = 0; c <= 0xFFFF; ++c) {
      if (!est_blanc(static_cast<char16_t>(c))) continue;
      if (!base.empty() && base.back().fin + 1u == c) base.back().fin = static_cast<char16_t>(c);
      else base.push_back({static_cast<char16_t>(c), static_cast<char16_t>(c)});
    }
  }
  if (e == m) { out.insert(out.end(), base.begin(), base.end()); return; }
  uint32_t d = 0;                                     // \D \S \W : le COMPLÉMENT
  for (const RxPlage& p : base) {
    if (p.debut > d) out.push_back({static_cast<char16_t>(d), static_cast<char16_t>(p.debut - 1)});
    d = p.fin + 1u;
  }
  if (d <= 0xFFFF) out.push_back({static_cast<char16_t>(d), u'\xFFFF'});
}

// L'EXTENSION DE L'ANNEXE B (ES2015 B.1.4), LICITE en ES5.1 : « An implementation
// may extend program syntax and regular expression pattern or flag syntax » (ES5.1
// §16, et §2). Décision du contrôleur, 29 octobre 2026 : le web réel écrit `\$`,
// `/{/`, `/]/`, `\1` sans groupe, et tous les navigateurs l'acceptent. Ce n'est
// PAS un écart (§20.1) : c'est une extension DÉCLARÉE (§20, ajoutée en 17b).
// Les points d'extension sont marqués « ANNEXE B » ci-dessous ; tout le reste
// est la grammaire d'ES5.1 §15.10.1.

// NcapturingParens AVANT l'analyse : `\2` est une rétro-référence ssi le motif
// ENTIER a au moins deux groupes (annexe B : sinon un échappement octal), et le
// groupe peut venir APRÈS (`\1(a)`). Une passe qui saute échappements et classes.
uint32_t compter_groupes(std::u16string_view m) {
  uint32_t n = 0;
  bool classe = false;
  for (size_t i = 0; i < m.size(); ++i) {
    const char16_t c = m[i];
    if (c == u'\\') { ++i; continue; }
    if (classe) { if (c == u']') classe = false; continue; }
    if (c == u'[') classe = true;
    else if (c == u'(' && !(i + 1 < m.size() && m[i + 1] == u'?')) ++n;
  }
  return n;
}

class AnalyseMotif {
 public:
  AnalyseMotif(std::u16string_view m, Interrupt& in, RegexProgram& p, std::u16string& err)
      : m_(m), in_(in), p_(p), err_(err) {}
  [[nodiscard]] RegexCompil programme();

 private:
  [[nodiscard]] int ch(size_t k = 0) const { return i_ + k < m_.size() ? m_[i_ + k] : -1; }
  void avancer(size_t n = 1) {
    i_ += n;
    in_.poll();   // UN POLL PAR UNITÉ LUE (§15.1, boucle n° 4)
    if (in_.stopped()) interrompu_ = true;
  }
  bool echouer(const std::u16string& raison) {
    if (err_.empty()) err_ = raison + u" (position " + ascii16(std::to_string(i_)) + u")";
    return false;
  }
  [[nodiscard]] bool ok() const { return err_.empty() && !interrompu_; }
  uint32_t ici() const { return static_cast<uint32_t>(p_.code.size()); }
  void emettre(RxOp op, uint32_t a = 0, int32_t b = 0) { p_.code.push_back({op, a, b}); }
  // UN CARACTÈRE. R3 y ajoute la branche CharCI du drapeau i.
  void emettre_caractere(char16_t u) { emettre(RxOp::Char, u); }

  bool disjonction();
  bool alternative();
  bool terme();
  // L'atome ; `simple` : une seule instruction à un caractère (course possible) ;
  // `assertion` : non quantifiable (^ $ \b \B -- ANNEXE B : (?= et (?! le sont).
  bool atome(bool& simple, bool& assertion);
  bool echappement(bool& simple, bool& assertion);
  bool classe();
  // CharacterEscape (§15.10.2.10, ANNEXE B comprise), ch(0) est l'unité qui suit
  // le `\`. `classe` : dans une classe, `\c` admet aussi un chiffre et `_`.
  bool echappement_caractere(char16_t& out, bool classe);
  // LegacyOctalEscapeSequence (ANNEXE B) : ch(0) est un chiffre octal.
  char16_t octal_herite();
  // `{n}`, `{n,}`, `{n,m}` À PARTIR de ch(0) == '{', SANS consommer : la longueur,
  // ou 0 si ce n'est pas un quantificateur (ANNEXE B : alors `{` est littéral).
  size_t quantificateur_en_accolades(uint64_t& mn, uint64_t& mx) const;
  bool quantificateur(uint32_t debut, bool simple, uint32_t paren_index);

  std::u16string_view m_;
  size_t i_ = 0;
  Interrupt& in_;
  RegexProgram& p_;
  std::u16string& err_;
  bool interrompu_ = false;
  size_t profondeur_ = 0;
  uint32_t groupes_ = 0;
  uint32_t total_groupes_ = 0;   // compter_groupes(), AVANT l'analyse
};

size_t AnalyseMotif::quantificateur_en_accolades(uint64_t& mn, uint64_t& mx) const {
  size_t k = 1;
  auto nombre = [&](uint64_t& n) {
    if (!est_chiffre(ch(k))) return false;
    n = 0;
    while (est_chiffre(ch(k))) {
      if (n < (uint64_t(1) << 40)) n = n * 10 + static_cast<uint64_t>(ch(k) - u'0');   // SATURÉ
      ++k;
    }
    return true;
  };
  if (!nombre(mn)) return 0;
  mx = mn;
  if (ch(k) == u',') {
    ++k;
    mx = kRxInfini;
    if (est_chiffre(ch(k))) nombre(mx);
  }
  return ch(k) == u'}' ? k + 1 : 0;
}

char16_t AnalyseMotif::octal_herite() {
  auto oct = [](int c) { return c >= u'0' && c <= u'7'; };
  uint32_t v = static_cast<uint32_t>(ch() - u'0');
  avancer();
  if (oct(ch())) {
    const bool trois = v <= 3;
    v = v * 8 + static_cast<uint32_t>(ch() - u'0');
    avancer();
    if (trois && oct(ch())) { v = v * 8 + static_cast<uint32_t>(ch() - u'0'); avancer(); }
  }
  return static_cast<char16_t>(v);   // au plus \377 = 255
}

bool AnalyseMotif::disjonction() {
  std::vector<uint32_t> sauts;
  uint32_t branche = ici();
  if (!alternative()) return false;
  while (ch() == u'|') {
    avancer();
    // Split DEVANT la branche déjà émise (sauts relatifs : elle se décale sans
    // relogement), Jump vers la fin derrière elle.
    p_.code.insert(p_.code.begin() + branche, RxInstr{RxOp::Split, 0, 0});
    sauts.push_back(ici());
    emettre(RxOp::Jump);
    p_.code[branche].b = static_cast<int32_t>(ici() - branche);
    branche = ici();
    if (!alternative()) return false;
  }
  for (uint32_t s : sauts) p_.code[s].b = static_cast<int32_t>(ici() - s);
  return true;
}

bool AnalyseMotif::alternative() {
  while (ok() && ch() >= 0 && ch() != u'|' && ch() != u')')
    if (!terme()) return false;
  return ok();
}

bool AnalyseMotif::terme() {
  const uint32_t debut = ici();
  const uint32_t paren_index = groupes_;
  bool simple = false, assertion = false;
  if (!atome(simple, assertion)) return false;
  const int c = ch();
  uint64_t mn = 0, mx = 0;
  // ANNEXE B : un `{` qui ne forme pas un quantificateur n'en est pas un (il sera
  // l'atome littéral suivant).
  if (c != u'*' && c != u'+' && c != u'?' && !(c == u'{' && quantificateur_en_accolades(mn, mx) > 0)) return true;
  if (assertion) return echouer(u"une assertion ne se répète pas");
  return quantificateur(debut, simple, paren_index);
}

bool AnalyseMotif::quantificateur(uint32_t debut, bool simple, uint32_t paren_index) {
  uint64_t mn = 0, mx = kRxInfini;
  const int c = ch();
  if (c == u'*') { avancer(); }
  else if (c == u'+') { mn = 1; avancer(); }
  else if (c == u'?') { mx = 1; avancer(); }
  else {
    avancer(quantificateur_en_accolades(mn, mx));   // terme() a vérifié qu'il en est un
    if (mx != kRxInfini && mx < mn) return echouer(u"quantificateur à l'envers ({n,m} avec m < n)");   // §15.10.2.5
  }
  bool gourmand = true;
  if (ch() == u'?') { gourmand = false; avancer(); }
  RxQuant q;
  // Saturés SOUS kRxInfini : un {n} plus grand que tout sujet (Str::kMaxLength) ne
  // change aucun résultat, et le budget de pas borne ce qu'il coûterait.
  q.min = static_cast<uint32_t>(std::min<uint64_t>(mn, kRxInfini - 1));
  q.max = mx == kRxInfini ? kRxInfini : static_cast<uint32_t>(std::min<uint64_t>(mx, kRxInfini - 1));
  q.gourmand = gourmand;
  const uint32_t iq = static_cast<uint32_t>(p_.quants.size());
  if (simple) {
    // UNE COURSE : [RepeatChar q][l'atome] -- aucune capture, aucun registre.
    p_.quants.push_back(q);
    p_.code.insert(p_.code.begin() + debut, RxInstr{RxOp::RepeatChar, iq, 0});
    return true;
  }
  q.compteur = p_.registres++;
  q.position = p_.registres++;
  q.cap_debut = 2 * (paren_index + 1);       // les groupes parenIndex+1 … parenIndex+parenCount
  q.cap_fin = 2 * (groupes_ + 1);
  p_.quants.push_back(q);
  // [RepeatInit][RepeatStart → sortie][RepeatEnter] atome [RepeatEnd → RepeatStart]
  p_.code.insert(p_.code.begin() + debut, {RxInstr{RxOp::RepeatInit, iq, 0}, RxInstr{RxOp::RepeatStart, iq, 0},
                                           RxInstr{RxOp::RepeatEnter, iq, 0}});
  const uint32_t start = debut + 1, fin = ici();
  emettre(RxOp::RepeatEnd, iq, -static_cast<int32_t>(fin - start));
  p_.code[start].b = static_cast<int32_t>(ici() - start);
  return true;
}

bool AnalyseMotif::atome(bool& simple, bool& assertion) {
  const int c = ch();
  switch (c) {
    case u'^': avancer(); emettre(RxOp::Bol); assertion = true; return true;
    case u'$': avancer(); emettre(RxOp::Eol); assertion = true; return true;
    case u'.': avancer(); emettre(RxOp::Any); simple = true; return true;
    case u'[': simple = true; return classe();
    case u'\\': return echappement(simple, assertion);
    case u'(': {
      // ⚠️ LA BORNE DE PROFONDEUR (§11.3) : vérifiée AVANT de descendre.
      if (++profondeur_ > kMaxNestingDepth)
        return echouer(u"imbrication de groupes trop profonde (" + ascii16(std::to_string(kMaxNestingDepth)) +
                       u" niveaux au plus)");
      avancer();
      if (ch() == u'?') {
        const int d = ch(1);
        if (d != u':' && d != u'=' && d != u'!') return echouer(u"`(?` inconnu (seuls `(?:`, `(?=`, `(?!` existent)");
        avancer(2);
        if (d == u':') {
          if (!disjonction()) return false;
        } else {
          const uint32_t look = ici();
          emettre(RxOp::LookStart, d == u'=' ? 1 : 0);
          if (!disjonction()) return false;
          emettre(RxOp::LookEnd);
          p_.code[look].b = static_cast<int32_t>(ici() - look);
          // ANNEXE B (QuantifiableAssertion) : `(?=a)*` est permis -- ni `simple`
          // ni `assertion` : une répétition générale, que le test du vide borne.
        }
      } else {
        const uint32_t k = ++groupes_;
        emettre(RxOp::Save, 2 * k);
        if (!disjonction()) return false;
        emettre(RxOp::Save, 2 * k + 1);
      }
      if (ch() != u')') return ok() ? echouer(u"`(` non fermée") : false;
      avancer();
      --profondeur_;
      return true;
    }
    case u')': return echouer(u"`)` sans `(`");
    case u'*': case u'+': case u'?': return echouer(u"quantificateur sans rien à répéter");
    case u'{': {
      // ANNEXE B (InvalidBracedQuantifier) : `{2}` en tête d'atome reste une
      // erreur ; tout autre `{` est un caractère (ExtendedPatternCharacter).
      uint64_t mn = 0, mx = 0;
      if (quantificateur_en_accolades(mn, mx) > 0) return echouer(u"quantificateur sans rien à répéter");
      avancer();
      emettre_caractere(u'{');
      simple = true;
      return true;
    }
    default:
      avancer();
      emettre_caractere(static_cast<char16_t>(c));
      simple = true;
      return true;
  }
}

bool AnalyseMotif::echappement_caractere(char16_t& out, bool classe) {
  const int c = ch();
  switch (c) {
    case u'f': out = 0x0C; avancer(); return true;
    case u'n': out = 0x0A; avancer(); return true;
    case u'r': out = 0x0D; avancer(); return true;
    case u't': out = 0x09; avancer(); return true;
    case u'v': out = 0x0B; avancer(); return true;
    case u'c': {
      const int l = ch(1);
      const bool lettre = (l >= u'a' && l <= u'z') || (l >= u'A' && l <= u'Z');
      // ANNEXE B (ClassControlLetter) : dans une classe, un chiffre ou `_` aussi.
      if (lettre || (classe && (est_chiffre(l) || l == u'_'))) {
        out = static_cast<char16_t>(l % 32);
        avancer(2);
        return true;
      }
      // ANNEXE B : `\c` sans lettre est un `\` LITTÉRAL ; le `c` (non consommé)
      // sera lu comme le caractère suivant.
      out = u'\\';
      return true;
    }
    case u'x': case u'u': {
      const size_t n = c == u'x' ? 2 : 4;
      uint32_t v = 0;
      bool hexa = true;
      for (size_t k = 1; k <= n && hexa; ++k) {
        const int h = valeur_hexa(ch(k));
        if (h < 0) hexa = false; else v = v * 16 + static_cast<uint32_t>(h);
      }
      if (hexa) { out = static_cast<char16_t>(v); avancer(n + 1); return true; }
      out = static_cast<char16_t>(c);   // ANNEXE B : `\x4` vaut « x4 »
      avancer();
      return true;
    }
    default:
      if (c < 0) return echouer(u"`\\` en fin de motif");
      // ANNEXE B (LegacyOctalEscapeSequence) : `\0`…`\377` ; `\8` et `\9` sont
      // des échappements d'identité.
      if (c >= u'0' && c <= u'7') { out = octal_herite(); return true; }
      // ANNEXE B (IdentityEscape) : TOUT caractère sauf `c` (traité plus haut).
      // ES5.1 refusait un IdentifierPart -- dont `$` : `/\$/` était une SyntaxError.
      out = static_cast<char16_t>(c);
      avancer();
      return true;
  }
}

bool AnalyseMotif::echappement(bool& simple, bool& assertion) {
  avancer();   // le `\`
  const int c = ch();
  if (c == u'b' || c == u'B') { avancer(); emettre(c == u'b' ? RxOp::WordB : RxOp::NotWordB); assertion = true; return true; }
  if (c >= u'1' && c <= u'9') {
    // DecimalEscape : une rétro-référence SI le motif a assez de groupes ; sinon
    // (ANNEXE B) un échappement octal ou d'identité, relu depuis le même chiffre.
    size_t k = 0;
    uint64_t n = 0;
    while (est_chiffre(ch(k))) {
      if (n < (uint64_t(1) << 40)) n = n * 10 + static_cast<uint64_t>(ch(k) - u'0');
      ++k;
    }
    if (n <= total_groupes_) {
      avancer(k);
      emettre(RxOp::Backref, static_cast<uint32_t>(n));
      return true;
    }
  }
  if (c == u'd' || c == u'D' || c == u's' || c == u'S' || c == u'w' || c == u'W') {
    avancer();
    const uint32_t k = static_cast<uint32_t>(p_.classes.size());
    RxClasse cl;
    cl.premiere = static_cast<uint32_t>(p_.plages.size());
    plages_de(static_cast<char16_t>(c), p_.plages);
    cl.n = static_cast<uint32_t>(p_.plages.size()) - cl.premiere;
    p_.classes.push_back(cl);
    emettre(RxOp::Class, k, 0);
    simple = true;
    return true;
  }
  char16_t u = 0;
  if (!echappement_caractere(u, false)) return false;
  emettre_caractere(u);
  simple = true;
  return true;
}

bool AnalyseMotif::classe() {
  avancer();   // `[`
  bool inverse = false;
  if (ch() == u'^') { inverse = true; avancer(); }
  std::vector<RxPlage> v;
  // Un ClassAtom : un caractère (ok_un = vrai) ou un ensemble (\d…).
  auto atome_de_classe = [&](char16_t& un, bool& ok_un) -> bool {
    ok_un = false;
    const int c = ch();
    if (c < 0) return echouer(u"classe `[` non fermée");
    if (c != u'\\') { un = static_cast<char16_t>(c); ok_un = true; avancer(); return true; }
    avancer();
    const int e = ch();
    // ClassEscape (§15.10.2.19) -- PAS AtomEscape : `\b` y vaut U+0008 (D.2 m20).
    if (e == u'b') { un = 0x08; ok_un = true; avancer(); return true; }
    // ANNEXE B : `\B` y vaut « B », et `\1` un échappement OCTAL (jamais une
    // rétro-référence : ES5.1 en faisait une erreur) -- par echappement_caractere.
    if (e == u'd' || e == u'D' || e == u's' || e == u'S' || e == u'w' || e == u'W') {
      avancer();
      plages_de(static_cast<char16_t>(e), v);
      return true;
    }
    if (!echappement_caractere(un, true)) return false;
    ok_un = true;
    return true;
  };
  while (ok() && ch() != u']') {
    char16_t a = 0, b = 0;
    bool un_a = false, un_b = false;
    if (!atome_de_classe(a, un_a)) return false;
    if (ch() == u'-' && ch(1) != u']' && ch(1) >= 0) {
      avancer();
      if (!atome_de_classe(b, un_b)) return false;
      // CharacterRange (§15.10.2.15) : deux caractères, dans l'ordre. ANNEXE B
      // (CharacterRangeOrUnion) : si un bout est un ENSEMBLE (`[\\d-z]`), c'est
      // l'union des deux et du `-` -- les plages de l'ensemble sont déjà dans v.
      if (!un_a || !un_b) {
        if (un_a) v.push_back({a, a});
        if (un_b) v.push_back({b, b});
        v.push_back({u'-', u'-'});
      } else {
        if (a > b) return echouer(u"plage de classe à l'envers");
        v.push_back({a, b});
      }
    } else if (un_a) {
      v.push_back({a, a});
    }
  }
  if (!ok()) return false;
  if (ch() != u']') return echouer(u"classe `[` non fermée");
  avancer();
  // UN ENSEMBLE : trié, fusionné. `[]` est VIDE (ne matche rien), `[^]` matche TOUT.
  std::sort(v.begin(), v.end(), [](const RxPlage& x, const RxPlage& y) { return x.debut < y.debut; });
  RxClasse cl;
  cl.premiere = static_cast<uint32_t>(p_.plages.size());
  for (const RxPlage& r : v) {
    if (p_.plages.size() > cl.premiere && uint32_t(p_.plages.back().fin) + 1 >= r.debut)
      p_.plages.back().fin = std::max(p_.plages.back().fin, r.fin);
    else
      p_.plages.push_back(r);
  }
  cl.n = static_cast<uint32_t>(p_.plages.size()) - cl.premiere;
  emettre(RxOp::Class, static_cast<uint32_t>(p_.classes.size()), inverse ? 1 : 0);
  p_.classes.push_back(cl);
  return true;
}

RegexCompil AnalyseMotif::programme() {
  total_groupes_ = compter_groupes(m_);
  if (!disjonction()) return interrompu_ ? RegexCompil::Interrompue : RegexCompil::Syntaxe;
  if (interrompu_) return RegexCompil::Interrompue;
  if (ch() == u')') { echouer(u"`)` sans `(`"); return RegexCompil::Syntaxe; }
  emettre(RxOp::Match);
  p_.captures = groupes_;
  return RegexCompil::Ok;
}

// S de §15.10.4.1 : `/` et fins de ligne échappés, "(?:)" pour le vide.
std::u16string source_echappee(std::u16string_view m) {
  if (m.empty()) return u"(?:)";
  std::u16string s;
  bool classe = false;
  for (size_t i = 0; i < m.size(); ++i) {
    const char16_t c = m[i];
    if (c == u'\\' && i + 1 < m.size()) {
      const char16_t d = m[i + 1];
      ++i;
      if (d == 0x0A) s += u"\\n"; else if (d == 0x0D) s += u"\\r";
      else if (d == 0x2028) s += u"\\u2028"; else if (d == 0x2029) s += u"\\u2029";
      else { s += c; s += d; }
      continue;
    }
    if (c == u'[') classe = true; else if (c == u']') classe = false;
    if (c == u'/' && !classe) s += u"\\/";
    else if (c == 0x0A) s += u"\\n"; else if (c == 0x0D) s += u"\\r";
    else if (c == 0x2028) s += u"\\u2028"; else if (c == 0x2029) s += u"\\u2029";
    else s += c;
  }
  return s;
}

}  // namespace

RegexCompil regex_compile(std::u16string_view motif, std::u16string_view drapeaux, Interrupt& in, RegexProgram& out,
                          std::u16string& erreur) {
  out = RegexProgram{};
  erreur.clear();
  // 1. LA TAILLE, AVANT TOUTE ANALYSE (§11.3).
  if (motif.size() > kMaxPatternBytes) {
    erreur = u"motif trop long (" + ascii16(std::to_string(kMaxPatternBytes)) + u" unités au plus)";
    return RegexCompil::Syntaxe;
  }
  // 2. LES DRAPEAUX (§15.10.4.1) : g, i, m, chacun une fois.
  for (char16_t f : drapeaux) {
    const uint8_t bit = f == u'g' ? kRegexGlobal : f == u'i' ? kRegexIgnoreCase : f == u'm' ? kRegexMultiline : 0;
    if (bit == 0) { erreur = u"drapeau inconnu `" + std::u16string(1, f) + u"`"; return RegexCompil::Syntaxe; }
    if (out.drapeaux & bit) { erreur = u"drapeau `" + std::u16string(1, f) + u"` répété"; return RegexCompil::Syntaxe; }
    out.drapeaux |= bit;
  }
  // ⚠️ RETIRÉ PAR LA TÂCHE R3 (la casse) : refus NOMMÉ et temporaire, sans cas.
  if (out.drapeaux & kRegexIgnoreCase) {
    erreur = u"drapeau `i` : arrive avec la tâche R3 du satellite RegExp";
    return RegexCompil::Syntaxe;
  }
  AnalyseMotif a(motif, in, out, erreur);
  const RegexCompil r = a.programme();
  if (r != RegexCompil::Ok) return r;
  out.source = source_echappee(motif);
  return RegexCompil::Ok;
}

}  // namespace sshos::web::js
```

  (⚠️ `regex_search` est **déclarée** dans `regex.hpp` et définie en R2 : aucun cas de R1 ne
  l'appelle, l'édition de liens passe. `regex_compile` et `regex_search` reçoivent leur mention
  d'**orpheline déclarée** dans `regex.hpp` — « appelant de production : le compilateur de scripts
  et `%RegexCreate` (satellite R4a, R4b) ; retirer cette mention à leur arrivée ».)
- [ ] **Step 8 : Release ET Debug, tout vert.** `couches.py --strict` et `hermeticite.py` → rc=0, et
  `hermeticite.py --module web/js/regex` mesure **deux** `.cpp` (`regex.cpp`, `regex_compile.cpp` ;
  `regex_exec.cpp` naît en R2) — le dire.
- [ ] **Step 9 : discrimination** (commit d'abord ; chaque retrait réel, puis
  `git checkout -- FICHIER && touch FICHIER`) :
  (a) déplacer le test de taille de `regex_compile` APRÈS l'analyse : le cas des 100 000 `(` rend
  « imbrication… » au lieu de « motif trop long » — rouge ; (b) retirer `if (++profondeur_ >
  kMaxNestingDepth)` : `web_js_regex_the_group_depth_is_bounded` **doit planter** sous ASan Debug
  (débordement de pile sur 60 000 niveaux) — le dire, avec la sortie d'ASan ; (c) remplacer `n <= total_groupes_` par `true` dans `echappement` : `\2(a)` devient une
  rétro-référence, son désassemblage rougit ; (c') retirer le test d'`InvalidBracedQuantifier` dans
  `atome` : `{2}` est accepté — rouge ; (c'') rendre à la branche `default` d'`echappement_caractere`
  le refus d'ES5.1 strict : `\$` est refusé — rouge ; (d) dans `atome_de_classe`,
  traiter `\b` comme `echappement` le fait : `[\b]` n'est plus `Class [\u0008]` — rouge ; (e) retirer
  le tri des plages : `[c-ea-bx]` ≠ `[xa-e]` — rouge ; (f) dans `couches.py`, rendre à `couche()` sa
  forme à deux segments : `--essai` rouge par le témoin **sur disque** (et par lui seul — le dire :
  c'est la preuve que le témoin passe par le code qu'il prouve) ; (g) retirer `"web/js/regex"`
  d'`AUTORISE` : `hermeticite.py` (sans `--essai`) rend 1 par la garde des sous-répertoires.
- [ ] **Step 10 : vérifications.** Noms neufs → 0 hors de `src/web/js/` : `kMaxPatternBytes`,
  `kMaxBacktrackSteps`, `kMaxBacktrackDepth`, `RegexFlag`, `kRegexGlobal`, `kRegexIgnoreCase`,
  `kRegexMultiline`, `RxOp`, `kRxOpCount`, `RxInstr`, `kRxInfini`, `RxQuant`, `RxPlage`, `RxClasse`,
  `RegexProgram`, `RegexCompil`, `regex_compile`, `RegexIssue`, `RegexStats`, `regex_search`,
  `regex_disassemble_for_tests`, `AnalyseMotif`, `source_echappee`, `plages_de`,
  `compter_groupes`, `octal_herite`, `quantificateur_en_accolades`, `total_groupes_` ; `grep -rn kMaxNestingDepth src/web/js/` → la définition dans `bornes.hpp`
  **seule** ; `nm build-release/CMakeFiles/sshos_core.dir/src/web/js/regex/*.o | grep _GLOBAL__sub_I_`
  → vide (⚠️ `plages_de` pour `\s` construit un vecteur LOCAL à chaque appel, jamais une statique de
  portée de fichier).
- [ ] **Step 11 : commit** — `feat(js): la feuille web/js/regex, son analyseur de motifs borne a l'entree`.

---

### Task R2 : la machine de retour arrière — pile explicite, compteurs, anticipations atomiques, captures, budget

**Pourquoi** (§11.2 points 1 à 6, §11.3, §11.4, §11.5) : c'est **le** piège du satellite — six points
de sémantique qui rendent « plausible et faux » quand on les rate, et une machine qui ne doit jamais
récurser ni grossir sans borne.

**Files :** Create `src/web/js/regex/regex_exec.cpp` ; Modify `tests/test_web_js_regex.cpp`.

**Interfaces :** Consumes `RegexProgram`, `RxOp`… (R1), `kMaxBacktrackDepth` (`bornes.hpp`).
Produces : la définition de `regex_search`.

**La forme du programme, que la machine suppose** (R1 l'émet ainsi ; le désassemblage la montre) :

```
alternance a|b        :  Split →L2 ; a ; Jump →fin ; L2: b ; fin:
groupe n              :  Save 2n ; … ; Save 2n+1
(?=…) / (?!…)         :  LookStart =|! →après ; … ; LookEnd ; après:
quantificateur général:  RepeatInit q ; L: RepeatStart q →sortie ; RepeatEnter q ; atome ; RepeatEnd q →L ; sortie:
atome à UN caractère  :  RepeatChar q ; (Char | CharCI | Any | Class) ; sortie:
```

**Les trois pièges, que le code ci-dessous tient et que les cas prouvent :**
1. **Un journal, pas des copies** : chaque écriture d'une capture ou d'un registre pousse d'abord
   l'ancienne valeur sur LA pile ; reculer, c'est dépiler en défaisant jusqu'au prochain point de
   choix. Une copie des captures par point de choix serait O(captures × pas).
2. **`LookEnd` d'une `(?=…)` réussie** jette les points de choix de son corps (**atomicité**, point 6)
   mais **garde son journal** : sans lui, un retour arrière plus bas laisserait les captures de
   l'anticipation en place (`/(?:(?=(a))ax|a)/` sur `"ab"` rendrait `"a"` au lieu d'`undefined`).
   Éprouvé : les deux mutations font rougir leur cas.
3. **La course** (`RepeatChar`) : un atome à un caractère quantifié prend **une** entrée de pile pour
   toute la course (`kCourse` rend un caractère à la fois) — `.*` sur 8 Mi unités tient en une entrée,
   et `kMaxBacktrackDepth` ne mord que sur les vraies explosions.

`src/web/js/regex/regex_exec.cpp`, ENTIER (R3 y ajoute la casse) :

```cpp
// src/web/js/regex/regex_exec.cpp -- LA MACHINE DE RETOUR ARRIÈRE (§11.3, tâche R2).
// ⚠️ PILE EXPLICITE, JAMAIS LA RÉCURSION (§11.3, la raison du §9) : le dépôt a deux
// SIGSEGV par récursion. UN journal de défaire (captures, registres) et les points
// de choix partagent la MÊME pile : retour_arriere, c'est dépiler en défaisant jusqu'au
// prochain point de choix.
#include <algorithm>
#include <utility>
#include <vector>
#include "web/js/bornes.hpp"
#include "web/js/regex/regex.hpp"

namespace sshos::web::js {
namespace {

enum GenreEntree : uint8_t {
  kChoix,         // pc, a = pos
  kCapture,       // a = case, b = ancienne valeur (int32 relu)
  kRegistre,      // a = registre, b = ancienne valeur
  kCourse,        // RepeatChar gourmand : pc = sortie, a = pos minimale, b = pos courante (> a)
  kCourseLente,   // RepeatChar paresseux : pc = le RepeatChar, a = pos courante, b = itérations
  kRegard,        // LookStart : pc = suite, a = pos, b = 1 positive / 0 négative
};
struct EntreePile { uint8_t genre; uint32_t pc; uint32_t a; uint32_t b; };

bool est_mot(char16_t c) {
  return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9') || c == u'_';
}
bool est_fin_de_ligne(char16_t c) { return c == 0x0A || c == 0x0D || c == 0x2028 || c == 0x2029; }

class MachineMotif {
 public:
  MachineMotif(const RegexProgram& p, std::u16string_view s, Interrupt& in, uint64_t budget, RegexStats* st)
      : p_(p), s_(s), n_(static_cast<uint32_t>(s.size())), in_(in), budget_(budget), stats_(st) {}
  [[nodiscard]] RegexIssue essayer(uint32_t debut, std::vector<int32_t>& captures);

 private:
  // UN PAS : le budget (kMaxBacktrackSteps), puis l'arrêt. Faux : `issue_` dit pourquoi.
  [[nodiscard]] bool pas(uint64_t n = 1) {
    pas_ += n;
    if (pas_ > budget_) { issue_ = RegexIssue::BudgetEpuise; return false; }
    in_.poll();
    if (in_.stopped()) { issue_ = RegexIssue::Interrompu; return false; }
    return true;
  }
  [[nodiscard]] bool pousser(const EntreePile& e) {
    if (pile_.size() >= kMaxBacktrackDepth) { issue_ = RegexIssue::PilePleine; return false; }
    pile_.push_back(e);
    if (stats_ && pile_.size() > stats_->pile_max) stats_->pile_max = pile_.size();
    return true;
  }
  // ÉCRIRE UNE CAPTURE OU UN REGISTRE, c'est D'ABORD journaliser l'ancienne valeur.
  [[nodiscard]] bool capture(uint32_t k, int32_t v) {
    if (caps_[k] == v) return true;
    if (!pousser({kCapture, 0, k, static_cast<uint32_t>(caps_[k])})) return false;
    caps_[k] = v;
    return true;
  }
  [[nodiscard]] bool registre(uint32_t r, uint32_t v) {
    if (!pousser({kRegistre, 0, r, regs_[r]})) return false;
    regs_[r] = v;
    return true;
  }
  // Canonicalize (§15.10.2.8) : l'identité sans le drapeau i (étape 1). R3 la remplace.
  [[nodiscard]] char16_t canon(char16_t c) const { return c; }
  [[nodiscard]] bool dans_classe(const RxClasse& k, char16_t c) const;
  [[nodiscard]] bool un_caractere(const RxInstr& m, uint32_t pos) const;
  // RECULER : dépiler en défaisant jusqu'au prochain point de choix, qui pose
  // pc et pos. Faux : plus rien à essayer (PasTrouve), ou `issue_` posée.
  [[nodiscard]] bool retour_arriere(uint32_t& pc, uint32_t& pos);

  const RegexProgram& p_;
  std::u16string_view s_;
  uint32_t n_;
  Interrupt& in_;
  uint64_t budget_;
  RegexStats* stats_;
  uint64_t pas_ = 0;
  RegexIssue issue_ = RegexIssue::PasTrouve;
  std::vector<int32_t> caps_;
  std::vector<uint32_t> regs_;
  std::vector<EntreePile> pile_;
};

bool MachineMotif::dans_classe(const RxClasse& k, char16_t c) const {
  const RxPlage* d = p_.plages.data() + k.premiere;
  const RxPlage* f = d + k.n;
  const RxPlage* x = std::upper_bound(d, f, c, [](char16_t v, const RxPlage& r) { return v < r.debut; });
  return x != d && c <= (x - 1)->fin;
}

bool MachineMotif::un_caractere(const RxInstr& m, uint32_t pos) const {
  const char16_t c = s_[pos];
  switch (m.op) {
    case RxOp::Char: return c == m.a;
    case RxOp::CharCI: return canon(c) == m.a;
    case RxOp::Any: return !est_fin_de_ligne(c);
    case RxOp::Class: return dans_classe(p_.classes[m.a], c) != (m.b == 1);
    default: return false;   // le compilateur n'émet RepeatChar que devant ces quatre
  }
}

bool MachineMotif::retour_arriere(uint32_t& pc, uint32_t& pos) {
  for (;;) {
    if (pile_.empty()) { issue_ = RegexIssue::PasTrouve; return false; }
    EntreePile& e = pile_.back();
    switch (e.genre) {
      case kCapture: caps_[e.a] = static_cast<int32_t>(e.b); pile_.pop_back(); continue;
      case kRegistre: regs_[e.a] = e.b; pile_.pop_back(); continue;
      case kChoix: pc = e.pc; pos = e.a; pile_.pop_back(); return pas();
      case kCourse:
        // Rendre UN caractère ; la dernière alternative quitte la pile.
        pos = --e.b;
        pc = e.pc;
        if (e.b == e.a) pile_.pop_back();
        return pas();
      case kCourseLente: {
        const RxQuant& q = p_.quants[p_.code[e.pc].a];
        if ((q.max == kRxInfini || e.b < q.max) && e.a < n_ && un_caractere(p_.code[e.pc + 1], e.a)) {
          pos = ++e.a;
          ++e.b;
          pc = e.pc + 2;
          if (q.max != kRxInfini && e.b >= q.max) pile_.pop_back();
          return pas();
        }
        pile_.pop_back();
        continue;
      }
      case kRegard: {
        const EntreePile m = e;
        pile_.pop_back();
        // Le CORPS a échoué en entier : une positive échoue (on continue de
        // retour_arriere), une NÉGATIVE réussit -- position restaurée, et ses captures
        // déjà DÉFAITES par les dépilements ci-dessus (§11.2 point 5).
        if (m.b == 1) continue;
        pc = m.pc;
        pos = m.a;
        return pas();
      }
    }
  }
}

RegexIssue MachineMotif::essayer(uint32_t debut, std::vector<int32_t>& captures) {
  caps_.assign(2 * (static_cast<size_t>(p_.captures) + 1), -1);
  regs_.assign(p_.registres, 0);
  pile_.clear();
  uint32_t pc = 0, pos = debut;
  const bool multiligne = (p_.drapeaux & kRegexMultiline) != 0;
  for (;;) {
    if (!pas()) return issue_;
    const RxInstr& i = p_.code[pc];
    if (stats_) { ++stats_->ops[static_cast<size_t>(i.op)]; stats_->pas = pas_; }
    bool echec = false;
    switch (i.op) {
      case RxOp::Char:
      case RxOp::CharCI:
      case RxOp::Any:
      case RxOp::Class:
        if (pos < n_ && un_caractere(i, pos)) { ++pos; ++pc; } else { echec = true; }
        break;
      case RxOp::Bol:
        if (pos == 0 || (multiligne && est_fin_de_ligne(s_[pos - 1]))) ++pc; else echec = true;
        break;
      case RxOp::Eol:
        if (pos == n_ || (multiligne && est_fin_de_ligne(s_[pos]))) ++pc; else echec = true;
        break;
      case RxOp::WordB:
      case RxOp::NotWordB: {
        const bool a = pos > 0 && est_mot(s_[pos - 1]);
        const bool b = pos < n_ && est_mot(s_[pos]);
        if ((a != b) == (i.op == RxOp::WordB)) ++pc; else echec = true;
        break;
      }
      case RxOp::Backref: {
        const int32_t d = caps_[2 * i.a], f = caps_[2 * i.a + 1];
        if (d < 0 || f < 0) { ++pc; break; }   // capture undefined : le VIDE (§11.2 point 4)
        const uint32_t len = static_cast<uint32_t>(f - d);
        if (len > n_ - pos) { echec = true; break; }
        if (!pas(len)) return issue_;
        for (uint32_t k = 0; k < len && !echec; ++k)
          echec = canon(s_[static_cast<uint32_t>(d) + k]) != canon(s_[pos + k]);
        if (!echec) { pos += len; ++pc; }
        break;
      }
      case RxOp::Split:
        if (!pousser({kChoix, pc + i.b, pos, 0})) return issue_;
        ++pc;
        break;
      case RxOp::Jump: pc += i.b; break;
      case RxOp::Save:
        if (!capture(i.a, static_cast<int32_t>(pos))) return issue_;
        ++pc;
        break;
      case RxOp::RepeatInit:
        if (!registre(p_.quants[i.a].compteur, 0)) return issue_;
        ++pc;
        break;
      case RxOp::RepeatStart: {
        const RxQuant& q = p_.quants[i.a];
        const uint32_t k = regs_[q.compteur];
        const uint32_t sortie = pc + i.b;
        if (q.max != kRxInfini && k >= q.max) { pc = sortie; break; }   // max atteint : c(x)
        if (k < q.min) { ++pc; break; }                                  // min pas atteint : m(xr, d)
        if (q.gourmand) {                                                // m(xr, d), PUIS c(x)
          if (!pousser({kChoix, sortie, pos, 0})) return issue_;
          ++pc;
        } else {                                                         // c(x), PUIS m(xr, d)
          if (!pousser({kChoix, pc + 1, pos, 0})) return issue_;
          pc = sortie;
        }
        break;
      }
      case RxOp::RepeatEnter: {
        // RepeatMatcher étapes 3-4 : les captures de l'ATOME remises à undefined
        // À CHAQUE ITÉRATION (§11.2 point 1), et la position de départ retenue
        // pour le test du vide de RepeatEnd.
        const RxQuant& q = p_.quants[i.a];
        if (!registre(q.position, pos)) return issue_;
        for (uint32_t c = q.cap_debut; c < q.cap_fin; ++c)
          if (!capture(c, -1)) return issue_;
        ++pc;
        break;
      }
      case RxOp::RepeatEnd: {
        // La continuation d de RepeatMatcher, étape 1 : une itération VIDE, une
        // fois le minimum atteint, ÉCHOUE (§11.2 point 2) -- sinon /(a*)*/ boucle.
        const RxQuant& q = p_.quants[i.a];
        const uint32_t k = regs_[q.compteur];
        if (k >= q.min && pos == regs_[q.position]) { echec = true; break; }
        if (!registre(q.compteur, k + 1)) return issue_;
        pc += i.b;
        break;
      }
      case RxOp::RepeatChar: {
        // UNE COURSE SUR UN ATOME À UN CARACTÈRE : une entrée de pile pour toute
        // la course, pas une par caractère -- `.*` sur 8 Mi unités tient en UNE.
        const RxQuant& q = p_.quants[i.a];
        const RxInstr& m = p_.code[pc + 1];
        uint32_t k = 0;
        const uint32_t but = q.gourmand ? q.max : q.min;
        while ((but == kRxInfini || k < but) && pos + k < n_ && un_caractere(m, pos + k)) {
          ++k;
          if (!pas()) return issue_;
        }
        if (k < q.min) { echec = true; break; }
        if (q.gourmand) {
          if (k > q.min && !pousser({kCourse, pc + 2, pos + q.min, pos + k})) return issue_;
        } else if (q.max == kRxInfini || k < q.max) {
          if (!pousser({kCourseLente, pc, pos + k, k})) return issue_;
        }
        pos += k;
        pc += 2;
        break;
      }
      case RxOp::LookStart:
        if (!pousser({kRegard, pc + i.b, pos, i.a})) return issue_;
        ++pc;
        break;
      case RxOp::LookEnd: {
        // Le corps a RÉUSSI. La marque est l'entrée kRegard la plus haute : une
        // anticipation intérieure est déjà RÉSOLUE (retirée) quand on arrive ici.
        size_t m = pile_.size();
        while (pile_[--m].genre != kRegard) {}
        const EntreePile marque = pile_[m];
        if (marque.b == 1) {
          // (?=…) RÉUSSIE : ATOMIQUE (§11.2 point 6) -- ses points de choix sont
          // JETÉS, mais son JOURNAL est GARDÉ : ses captures survivent (point 5)
          // et un retour arrière plus bas doit encore pouvoir les défaire.
          size_t w = m;
          for (size_t r = m + 1; r < pile_.size(); ++r)
            if (pile_[r].genre == kCapture || pile_[r].genre == kRegistre) pile_[w++] = pile_[r];
          pile_.resize(w);
          pos = marque.a;
          ++pc;
        } else {
          // (?!…) dont le corps a réussi : elle ÉCHOUE. Tout ce qu'a fait le
          // corps est DÉFAIT, marque comprise, puis on recule plus bas.
          while (pile_.size() > m) {
            const EntreePile& e = pile_.back();
            if (e.genre == kCapture) caps_[e.a] = static_cast<int32_t>(e.b);
            else if (e.genre == kRegistre) regs_[e.a] = e.b;
            pile_.pop_back();
          }
          echec = true;
        }
        break;
      }
      case RxOp::Match:
        caps_[0] = static_cast<int32_t>(debut);
        caps_[1] = static_cast<int32_t>(pos);
        captures = caps_;
        return RegexIssue::Trouve;
      case RxOp::kCount: break;
    }
    if (echec && !retour_arriere(pc, pos)) return issue_;
  }
}

}  // namespace

RegexIssue regex_search(const RegexProgram& p, std::u16string_view sujet, size_t depuis, size_t jusqu_a,
                        Interrupt& in, uint64_t budget, std::vector<int32_t>& captures, RegexStats* stats) {
  MachineMotif m(p, sujet, in, budget, stats);
  for (size_t i = depuis; i <= jusqu_a; ++i) {
    const RegexIssue r = m.essayer(static_cast<uint32_t>(i), captures);
    if (r != RegexIssue::PasTrouve) return r;
  }
  return RegexIssue::PasTrouve;
}

}  // namespace sshos::web::js
```

- [ ] **Step 1 : les cas.** Dans l'espace anonyme de `tests/test_web_js_regex.cpp`, après `dis()` :

```cpp
// LE RÉSULTAT D'UNE RECHERCHE depuis 0, dans la forme de exec : « index|g0|g1… »,
// U pour undefined, « null », ou l'issue nommée (BUDGET, PILE, INTERROMPU).
std::string ex(std::u16string_view motif, std::u16string_view sujet, std::u16string_view drapeaux = u"",
               uint64_t budget = kMaxBacktrackSteps, RegexStats* st = nullptr) {
  Interrupt in;
  RegexProgram p;
  std::u16string err;
  if (regex_compile(motif, drapeaux, in, p, err) != RegexCompil::Ok) return "SyntaxError: " + utf8(err);
  std::vector<int32_t> c;
  switch (regex_search(p, sujet, 0, sujet.size(), in, budget, c, st)) {
    case RegexIssue::PasTrouve: return "null";
    case RegexIssue::BudgetEpuise: return "BUDGET";
    case RegexIssue::PilePleine: return "PILE";
    case RegexIssue::Interrompu: return "INTERROMPU";
    case RegexIssue::Trouve: break;
  }
  std::string r = std::to_string(c[0]);
  for (size_t k = 0; k < c.size(); k += 2)
    r += c[k] < 0 ? std::string("|U") : "|" + u8(sujet.substr(static_cast<size_t>(c[k]), static_cast<size_t>(c[k + 1] - c[k])));
  return r;
}
```

  puis, en fin de fichier :

```cpp
// ---------------------------------------------------------------- R2 : la machine

// LES SIX POINTS DU §11.2, chacun avec sa forme fausse en commentaire.
TEST(web_js_regex_the_six_points_of_section_11_2) {
  CHECK_EQ(ex(u"(?:(a)|b)+", u"ab"), std::string("0|ab|U"));               // 1 : sinon "a"
  CHECK_EQ(ex(u"(z)((a+)?(b+)?(c))*", u"zaacbbbcac"), std::string("0|zaacbbbcac|z|ac|a|U|c"));   // 1 : sinon "bbb"
  CHECK_EQ(ex(u"(a*)*", u"b"), std::string("0||U"));                        // 2 : sinon une boucle
  CHECK_EQ(ex(u"(a*)b\\1+", u"baaaac"), std::string("0|b|"));               // 2
  CHECK_EQ(ex(u"a|ab", u"abc"), std::string("0|a"));                         // 3 : sinon "ab"
  CHECK_EQ(ex(u"((a)|(ab))((c)|(bc))", u"abc"), std::string("0|abc|a|a|U|bc|U|bc"));
  CHECK_EQ(ex(u"\\1(a)", u"aa"), std::string("0|a|a"));                     // 4 : sinon null
  CHECK_EQ(ex(u"(a)|\\1b", u"b"), std::string("0|b|U"));
  CHECK_EQ(ex(u"(?=(a))", u"a"), std::string("0||a"));                      // 5 : (?= garde ses captures
  CHECK_EQ(ex(u"(?!(a))b", u"b"), std::string("0|b|U"));                    // 5 : (?! les annule
  CHECK_EQ(ex(u"(?=(a|ab))\\1c", u"abc"), std::string("null"));             // 6 : sinon 0|abc|ab
  CHECK_EQ(ex(u"(?:(?=(a))ax|a)", u"ab"), std::string("0|a|U"));            // 6 : le JOURNAL survit à la troncature
}

// Les exemples d'ES5.1 §15.10.2, rejoués tels que la norme les écrit.
TEST(web_js_regex_the_examples_of_es51_15_10_2) {
  CHECK_EQ(ex(u"a[a-z]{2,4}", u"abcdefghi"), std::string("0|abcde"));
  CHECK_EQ(ex(u"a[a-z]{2,4}?", u"abcdefghi"), std::string("0|abc"));
  CHECK_EQ(ex(u"(aa|aabaac|ba|b|c)*", u"aabaac"), std::string("0|aaba|ba"));
  CHECK_EQ(ex(u"(?=(a+))", u"baaabac"), std::string("1||aaa"));
  CHECK_EQ(ex(u"(?=(a+))a*b\\1", u"baaabac"), std::string("3|aba|a"));
  CHECK_EQ(ex(u"(.*?)a(?!(a+)b\\2c)\\2(.*)", u"baaabaac"), std::string("0|baaabaac|ba|U|abaac"));
  CHECK_EQ(ex(u"^(a+)\\1*,\\1+$", u"aaaaaaaaaa,aaaaaaaaaaaaaaa"), std::string("0|aaaaaaaaaa,aaaaaaaaaaaaaaa|aaaaa"));
}

TEST(web_js_regex_assertions_classes_and_escapes_match_as_es51_says) {
  CHECK_EQ(ex(u"[]", u"a"), std::string("null"));                           // [] ne matche RIEN
  CHECK_EQ(ex(u"[^]", u"\n"), std::string("0|\\u000a"));                    // [^] matche TOUT
  CHECK_EQ(ex(u".", u"\n"), std::string("null"));
  CHECK_EQ(ex(u"a.c", u"a\u2028c"), std::string("null"));
  CHECK_EQ(ex(u"[\\b]", u"x\by"), std::string("1|\\u0008"));                // \b dans une classe : U+0008
  CHECK_EQ(ex(u"\\bfoo\\b", u"a foo b"), std::string("2|foo"));
  CHECK_EQ(ex(u"\\Bo\\B", u"foo"), std::string("1|o"));
  CHECK_EQ(ex(u"^b", u"a\nb"), std::string("null"));
  CHECK_EQ(ex(u"^b", u"a\nb", u"m"), std::string("2|b"));
  CHECK_EQ(ex(u"a$", u"a\nb", u"m"), std::string("0|a"));
  CHECK_EQ(ex(u"\\s+", u"a \u00a0\ufeff\u2029b"), std::string("1| \\u00a0\\ufeff\\u2029"));   // \s = est_blanc
  CHECK_EQ(ex(u"\\s", u"\u180e"), std::string("null"));                     // U+180E : pas un blanc (Unicode 3)
  CHECK_EQ(ex(u"\\S", u" \u3000x"), std::string("2|x"));
  CHECK_EQ(ex(u"\\x41\\u0042\\cA\\0", std::u16string(u"AB\u0001") + std::u16string(1, u'\0')), std::string("0|AB\\u0001\\u0000"));
  CHECK_EQ(ex(u"[a-c-e]", u"-"), std::string("0|-"));
  CHECK_EQ(ex(u"(a){0}b", u"ab"), std::string("1|b|U"));
  CHECK_EQ(ex(u"(a{0,2}){2,3}b", u"aaab"), std::string("0|aaab|a"));
  CHECK_EQ(ex(u"(?:a|())*b", u"aab"), std::string("0|aab|U"));
  CHECK_EQ(ex(u"(()|a)+b", u"ab"), std::string("0|ab|a|U"));
  CHECK_EQ(ex(u"(a?)??b", u"ab"), std::string("0|ab|a"));
  CHECK_EQ(ex(u"^(?:(a)|(b))+$", u"ab"), std::string("0|ab|U|b"));
  CHECK_EQ(ex(u"a*ab", u"aaab"), std::string("0|aaab"));                   // une course RENDUE caractère par caractère
  CHECK_EQ(ex(u"a{2,4}?b", u"aaaaab"), std::string("1|aaaab"));            // une course paresseuse PROLONGÉE
}

// L'ANNEXE B À L'APPARIEMENT (décision du contrôleur) : rejoué contre Node.
TEST(web_js_regex_annex_b_extensions_match_as_browsers_do) {
  CHECK_EQ(ex(u"\\$\\{(\\w+)\\}", u"${ab}"), std::string("0|${ab}|ab"));
  CHECK_EQ(ex(u"\\2(a)", u"\u0002a"), std::string("0|\\u0002a|a"));
  CHECK_EQ(ex(u"(a)\\2", u"a\u0002"), std::string("0|a\\u0002|a"));         // \2 > 1 groupe : octal
  CHECK_EQ(ex(u"\\10(a)", u"\u0008a"), std::string("0|\\u0008a|a"));         // \10 : octal 10 = U+0008
  CHECK_EQ(ex(u"\\377", u"\u00ff"), std::string("0|\\u00ff"));
  CHECK_EQ(ex(u"[\\c1]", u"\u0011"), std::string("0|\\u0011"));
  CHECK_EQ(ex(u"\\c", u"\\c"), std::string("0|\\c"));
  CHECK_EQ(ex(u"\\u12", u"u12"), std::string("0|u12"));
  CHECK_EQ(ex(u"a{", u"a{"), std::string("0|a{"));
  CHECK_EQ(ex(u"[\\d-z]", u"-"), std::string("0|-"));
  CHECK_EQ(ex(u"[\\d-z]", u"y"), std::string("null"));
  CHECK_EQ(ex(u"(?=a)*", u"b"), std::string("0|"));
  CHECK_EQ(ex(u"(?=(a))+a", u"a"), std::string("0|a|a"));
  CHECK_EQ(ex(u"(?!a){2}b", u"b"), std::string("0|b"));
}

// §11.4 : DEUX bornes, NOMMÉES. La main est rendue -- jamais un « pas trouvé ».
TEST(web_js_regex_catastrophic_backtracking_hits_a_named_budget) {
  CHECK_EQ(ex(u"(a*)*b", std::u16string(30, u'a'), u"", 200000), std::string("BUDGET"));
  CHECK_EQ(ex(u"(a+)+b", std::u16string(30, u'a'), u"", 200000), std::string("BUDGET"));
  CHECK_EQ(ex(u"(a+)+b", std::u16string(12, u'a') + u"b"), std::string("0|aaaaaaaaaaaab|aaaaaaaaaaaa"));
}

TEST(web_js_regex_the_backtrack_stack_is_bounded_and_a_run_takes_one_entry) {
  RegexStats st;
  CHECK_EQ(ex(u"(a|b)*", std::u16string(300000, u'a'), u"", kMaxBacktrackSteps, &st), std::string("PILE"));
  CHECK(st.pile_max == kMaxBacktrackDepth);
  RegexStats course;
  const std::u16string grand(Str::kMaxLength, u'x');
  CHECK_EQ(ex(u".*$", grand, u"", kMaxBacktrackSteps, &course).substr(0, 2), std::string("0|"));
  CHECK(course.pile_max <= 1);                                             // UNE entrée pour 8 Mi unités
}

TEST(web_js_regex_matching_yields_to_a_stop_and_replays_from_scratch) {
  Interrupt in0;
  RegexProgram p;
  std::u16string err;
  REQUIRE(regex_compile(u"(a+)+c|a", u"", in0, p, err) == RegexCompil::Ok);
  const std::u16string s = std::u16string(18, u'a') + u"b";
  std::vector<int32_t> c(4, 7);
  int appels = 0;
  Interrupt in([&] { return ++appels == 2; });
  CHECK(regex_search(p, s, 0, s.size(), in, kMaxBacktrackSteps, c, nullptr) == RegexIssue::Interrompu);
  CHECK(c[0] == 7 && c[1] == 7);                                          // RIEN écrit (§11.5)
  Interrupt suite;
  REQUIRE(regex_search(p, s, 0, s.size(), suite, kMaxBacktrackSteps, c, nullptr) == RegexIssue::Trouve);
  CHECK(c[0] == 0 && c[1] == 1);
}
```

  (Chaque attendu de ce bloc a été rejoué contre Node v20.20.0 : sans le drapeau `i`, sur ces motifs,
  ES2015 et ES5.1 ne diffèrent pas. Les exemples de `web_js_regex_the_examples_of_es51_15_10_2` sont
  ceux du texte d'ES5.1, §15.10.2.3, .5, .8.)
- [ ] **Step 2 : rouge** (édition de liens : `regex_search` indéfinie).
- [ ] **Step 3 : implémenter** — le fichier ci-dessus.
- [ ] **Step 4 : Release ET Debug.** Le cas de la course parcourt 8 Mi unités : rapporter sa durée
  en Debug (attendu : quelques secondes ; au-delà de la moitié du garde-temps du harnais, le dire).
- [ ] **Step 5 : discrimination.** (a) Retirer la boucle de remise à `undefined` de `RepeatEnter` :
  le point 1 rougit (`"0|ab|a"`). (b) Retirer le test du vide de `RepeatEnd` : `(a*)*` sur `"b"` rend
  `BUDGET` — rouge. (c) Remplacer la compaction de `LookEnd` positive par rien (`pos = marque.a; ++pc;`
  seulement) : `(?=(a|ab))\1c` rend `0|abc|ab` — rouge (éprouvé). (d) Garder la compaction mais ne
  pas recopier les entrées `kCapture`/`kRegistre` : `(?:(?=(a))ax|a)` rend `0|a|a` — rouge (éprouvé).
  (e) Dans `RepeatChar` gourmand, ne pas pousser `kCourse` : `a*ab` sur `"aaab"` rend `null` — rouge.
  (f) Retirer le test de `kMaxBacktrackDepth` dans `pousser` : `(a|b)*` sur 300 000 `a` trouve — rouge.
  (g) Dans `regex_search`, réinitialiser le budget à chaque position de départ : les deux cas de
  budget restent rouges ? Le dire (ils peuvent rester verts : 30 positions × 200 000 — c'est alors un
  cas de plus à écrire, sur un sujet long où chaque position est bon marché).
- [ ] **Step 6 : vérifications.** Noms neufs (`MachineMotif`, `EntreePile`, `GenreEntree`,
  `retour_arriere`, `un_caractere`, `est_mot`, `est_fin_de_ligne`) → 0 hors de `src/web/js/` ;
  `grep -n "regex_search\|essayer" src/web/js/regex/regex_exec.cpp` : aucune fonction ne s'appelle
  elle-même (pas de récursion) ; `hermeticite.py`, `couches.py --strict`.
- [ ] **Step 7 : commit** — `feat(js): la machine de motifs, pile explicite, anticipations atomiques, budget nomme`.

---

### Task R3 : la casse — `Canonicalize` sur la table générée, les classes et les rétro-références sous `i`

**Pourquoi** (§11.7, D.2 m19, m21) : `/…/i` exige Canonicalize (ES5.1 §15.10.2.8), et ses deux
clauses sont ce qui le distingue d'un `toUpperCase` (étape 3 : une majuscule de plusieurs unités est
rejetée ; étape 5 : un non-ASCII ne se replie pas vers l'ASCII). `canonicaliser()` est livrée par 10b
(orpheline déclarée) ; elle reçoit ici son appelant de production. Et deux règles qu'aucun point du
§11.2 n'écrit (m19) : une **classe** sous `i` matche si **un de ses membres** a la même forme
canonique (« there exists a member a of set A such that Canonicalize(a) == cc », CharacterSetMatcher),
donc `[^…]` est le complément de **cette** fermeture ; une **rétro-référence** canonicalise à
l'appariement.

**Files :** Modify `src/web/js/regex/regex_compile.cpp`, `src/web/js/regex/regex_exec.cpp`,
`src/web/js/casse.hpp` (retirer la mention « ⚠️ ORPHELINE DÉCLARÉE » de `canonicaliser`),
`tests/test_web_js_regex.cpp`.

**Interfaces :** Consumes `canonicaliser(char16_t)` (`casse.hpp`, plan B 10b — l'en-tête inclut
`<cstdint>` depuis la correction de l'incohérence n° 1 dans B : le vérifier). Produces : rien de
public.

**Le choix, et pourquoi pas l'autre :** la fermeture `{Canonicalize(a) : a ∈ A}` calculée **à la
compilation** coûterait jusqu'à 65 536 appels **par classe** (`A` est l'ensemble AVANT inversion, et
`[\s\S]` ou `[\u0000-\uFFFF]` valent tout le BMP) — un motif de 64 Ki unités en ferait des
milliards. Retenu : les **antécédents** de Canonicalize, calculés **une fois par
processus** dans une statique locale de fonction (65 536 appels, quelques milliers de couples), et à
l'appariement on teste `cc` puis chaque antécédent de `cc` dans `A` (recherche dichotomique). Mesurer
la construction (Step 4).

- [ ] **Step 1 : les cas** (en fin de `tests/test_web_js_regex.cpp`) — ⚠️ les attendus ont été
  rejoués contre Node, dont la table de casse n'est pas celle de 10b (Unicode 15.1.0, générée) :
  **les relire au rouge contre la vraie table**, en particulier `µ`, `Ǆ`/`ǅ`, `ς`/`σ`.
  Le cas de couverture des instructions vit ici : `CharCI` n'existe qu'avec la casse.

```cpp
// ---------------------------------------------------------------- R3 : la casse

TEST(web_js_regex_ignore_case_uses_canonicalize_and_its_two_clauses) {
  CHECK_EQ(ex(u"\u00e9", u"\u00c9", u"i"), std::string("0|\\u00c9"));
  CHECK_EQ(ex(u"k", u"\u212a", u"i"), std::string("null"));                // Kelvin : étape 5
  CHECK_EQ(ex(u"\u212a", u"k", u"i"), std::string("null"));
  CHECK_EQ(ex(u"s", u"\u017f", u"i"), std::string("null"));                // ſ : étape 5
  CHECK_EQ(ex(u"\u0131", u"I", u"i"), std::string("null"));                // ı : étape 5
  CHECK_EQ(ex(u"\u0130", u"i", u"i"), std::string("null"));                // İ : sa majuscule est elle-même
  CHECK_EQ(ex(u"i", u"\u0130", u"i"), std::string("null"));
  CHECK_EQ(ex(u"\u0130", u"\u0130", u"i"), std::string("0|\\u0130"));
  CHECK_EQ(ex(u"\u00df", u"SS", u"i"), std::string("null"));                    // étape 3 : SS fait deux unités
  CHECK_EQ(ex(u"ss", u"\u00df", u"i"), std::string("null"));
  CHECK_EQ(ex(u"\u1e9e", u"\u00df", u"i"), std::string("null"));
  CHECK_EQ(ex(u"\u00df", u"\u00df", u"i"), std::string("0|\\u00df"));
  CHECK_EQ(ex(u"\u00b5", u"\u039c", u"i"), std::string("0|\\u039c"));       // µ -> Μ (>= 128 des deux côtés)
  CHECK_EQ(ex(u"\u01c4", u"\u01c5", u"i"), std::string("0|\\u01c5"));
}

// D.2 m19 : sous i, une classe matche si UN de ses membres a la même forme
// canonique -- et [^…] est le complément de CETTE fermeture.
TEST(web_js_regex_ignore_case_classes_and_backreferences) {
  CHECK_EQ(ex(u"[^a]", u"A", u"i"), std::string("null"));
  CHECK_EQ(ex(u"[^\\W]", u"i", u"i"), std::string("0|i"));                // la NOTE de §15.10.2.8
  CHECK_EQ(ex(u"[^\\W]", u"s", u"i"), std::string("0|s"));
  CHECK_EQ(ex(u"[a-z]", u"\u017f", u"i"), std::string("null"));
  CHECK_EQ(ex(u"[a-z]", u"\u212a", u"i"), std::string("null"));
  CHECK_EQ(ex(u"\\w", u"\u017f", u"i"), std::string("null"));
  CHECK_EQ(ex(u"[E-F]", u"e", u"i"), std::string("0|e"));                  // NOTE 2 de §15.10.2.16
  CHECK_EQ(ex(u"[E-f]", u"[", u"i"), std::string("0|["));
  CHECK_EQ(ex(u"[\u03c3]", u"\u03a3", u"i"), std::string("0|\\u03a3"));
  CHECK_EQ(ex(u"\u03c3", u"\u03c2", u"i"), std::string("0|\\u03c2"));       // ς et σ ont la même majuscule
  CHECK_EQ(ex(u"[^\u01c5]", u"\u01c6", u"i"), std::string("null"));
  CHECK_EQ(ex(u"(a)\\1", u"aA", u"i"), std::string("0|aA|a"));             // la rétro-référence canonicalise
  CHECK_EQ(ex(u"(\u00e9)\\1", u"\u00e9\u00c9", u"i"), std::string("0|\\u00e9\\u00c9|\\u00e9"));
  CHECK_EQ(ex(u"(a)\\1", u"aA"), std::string("null"));                     // sans i : à l'unité
}

// L'O6 DU SATELLITE : -Wswitch garantit une BRANCHE par instruction, pas qu'elle
// soit ÉMISE ni EXÉCUTÉE. Chaque RxOp doit être atteinte par ce corpus, NOMMÉE sinon.
TEST(web_js_regex_every_instruction_is_reached) {
  RegexStats st;
  const std::pair<const char16_t*, const char16_t*> corpus[] = {
    {u"a|b", u"a"}, {u"a|b", u"b"}, {u"[a-c]", u"b"}, {u".", u"x"}, {u"^a$", u"a"}, {u"\\bx\\B", u"xy"}, {u"(a)\\1", u"aa"},
    {u"(?:ab)+", u"abab"}, {u"a*?b", u"aab"}, {u"(?=a)a", u"a"}, {u"(?!b)a", u"a"},
  };
  for (const auto& [m, s] : corpus) (void)ex(m, s, u"", kMaxBacktrackSteps, &st);
  (void)ex(u"k", u"K", u"i", kMaxBacktrackSteps, &st);                    // CharCI (R3)
  static const char* const kNoms[] = {"Char", "CharCI", "Any", "Class", "Bol", "Eol", "WordB", "NotWordB",
                                      "Backref", "Split", "Jump", "Save", "RepeatInit", "RepeatStart",
                                      "RepeatEnter", "RepeatEnd", "RepeatChar", "LookStart", "LookEnd", "Match"};
  static_assert(std::size(kNoms) == kRxOpCount);
  for (size_t i = 0; i < kRxOpCount; ++i)
    if (st.ops[i] == 0) {
      std::printf("    instruction jamais atteinte : %s\n", kNoms[i]);
      CHECK(false);
    }
}
```

- [ ] **Step 2 : rouge** (`/k/i` est refusé par le refus temporaire de R1 : tous les cas `i` rendent
  `SyntaxError: drapeau `i` : arrive avec…`).
- [ ] **Step 3 : implémenter.** Dans `regex_compile.cpp` : inclure `web/js/casse.hpp` ; **retirer** le
  bloc « ⚠️ RETIRÉ PAR LA TÂCHE R3 » de `regex_compile` ; `emettre_caractere` devient :

```cpp
  // UN CARACTÈRE : sous i, CharCI porte Canonicalize(u), et la machine compare
  // Canonicalize(sujet[e]) -- les deux côtés, comme CharacterSetMatcher (R3).
  void emettre_caractere(char16_t u) {
    if (p_.drapeaux & kRegexIgnoreCase) emettre(RxOp::CharCI, canonicaliser(u));
    else emettre(RxOp::Char, u);
  }
```

  Dans `regex_exec.cpp` : inclure `web/js/casse.hpp` ; dans l'espace anonyme, avant la classe :

```cpp
// LES ANTÉCÉDENTS DE Canonicalize (R3) : les couples (cu, ch) tels que
// canonicaliser(ch) == cu et ch != cu, triés. Construits UNE fois par processus
// (statique LOCALE de fonction : aucun constructeur global), 65 536 appels.
using Antecedent = std::pair<char16_t, char16_t>;
const std::vector<Antecedent>& antecedents() {
  static const std::vector<Antecedent> t = [] {
    std::vector<Antecedent> v;
    for (uint32_t c = 0; c <= 0xFFFF; ++c) {
      const char16_t cu = canonicaliser(static_cast<char16_t>(c));
      if (cu != c) v.push_back({cu, static_cast<char16_t>(c)});
    }
    std::sort(v.begin(), v.end());
    return v;
  }();
  return t;
}
```

  dans `MachineMotif` : le membre `bool ci_;` (après `stats_`), initialisé par
  `ci_((p.drapeaux & kRegexIgnoreCase) != 0)` ; `canon()` et la déclaration neuve :

```cpp
  // Canonicalize (§15.10.2.8) : l'identité sans le drapeau i (étape 1).
  [[nodiscard]] char16_t canon(char16_t c) const { return ci_ ? canonicaliser(c) : c; }
  // CharacterSetMatcher sous i : « il existe a dans A tel que Canonicalize(a) ==
  // Canonicalize(ch) » -- PAS « Canonicalize(ch) dans A » (D.2 m19 : [^a]/i sur "A").
  [[nodiscard]] bool dans_classe_ci(const RxClasse& k, char16_t c) const;
```

```cpp
bool MachineMotif::dans_classe_ci(const RxClasse& k, char16_t c) const {
  const char16_t cc = canonicaliser(c);
  if (canonicaliser(cc) == cc && dans_classe(k, cc)) return true;
  const std::vector<Antecedent>& t = antecedents();
  for (auto it = std::lower_bound(t.begin(), t.end(), Antecedent{cc, 0}); it != t.end() && it->first == cc; ++it)
    if (dans_classe(k, it->second)) return true;
  return false;
}
```

  et le cas `Class` d'`un_caractere` :

```cpp
    case RxOp::Class:
      return (ci_ ? dans_classe_ci(p_.classes[m.a], c) : dans_classe(p_.classes[m.a], c)) != (m.b == 1);
```

  (La rétro-référence et `CharCI` passent déjà par `canon()` depuis R2 : c'est ce qui change leur
  sens ici.) `casse.hpp` : retirer « ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est le
  satellite RegExp (tâche R3 de son plan) ; retirer cette mention à son arrivée. »
- [ ] **Step 4 : Release ET Debug.** Mesurer la construction d'`antecedents()` (dix passes dans un
  processus neuf chacune — c'est une statique : un banc `web_js_bench_regex_case_antecedents` qui
  appelle une fois `regex_search` sous `i` dans un sous-processus, ou à défaut une mesure manuelle
  rapportée avec sa commande) et la **taille** de la table (le nombre de couples) : rapporter, ne pas
  graver.
- [ ] **Step 5 : discrimination.** (a) Dans `canonicaliser` (10b), retirer l'étape 5 : `k`/K, `s`/`ſ`,
  `[^\W]`/`i` rougissent. (b) Remplacer `dans_classe_ci` par `dans_classe(k, canonicaliser(c))` :
  `[^a]` sur `"A"` rend `0|A` — rouge. (c) Faire comparer la rétro-référence à l'unité (sans
  `canon`) : `(a)\1` sur `"aA"` sous `i` rend `null` — rouge. (d) Émettre `Char` au lieu de `CharCI`
  sous `i` : `é`/`É` rougit. (e) Retirer `CharCI` du corpus de couverture : le cas la NOMME.
- [ ] **Step 6 : vérifications.** `grep -rn "ORPHELINE" src/web/js/casse.hpp` → rien ; noms neufs
  (`antecedents`, `Antecedent`, `dans_classe_ci`) → 0 ; `nm …/regex/regex_exec.cpp.o | grep
  _GLOBAL__sub_I_` → vide (la statique est LOCALE) ; `hermeticite.py` : `casse.hpp` et
  `case_table.hpp` sont dans la clôture de la feuille, permis.
- [ ] **Step 7 : commit** — `feat(js): la casse des motifs, Canonicalize et ses deux clauses, classes et retro-references sous i`.

---

### Task R4a : la cellule `Regex`, l'opcode `NewRegex`, les littéraux, et `RegExp.prototype`

**Pourquoi ici** (§11.6, décisions n° 3 et 6) : un littéral est compilé **avec le script** (erreur
précoce, ES5.1 §7.8.5) et instancié **à chaque évaluation** ; le programme vit dans le `Chunk`. Et
`RegExp.prototype` est lui-même une RegExp (ES5.1 §15.10.6). Cette tâche pose la cellule et son
producteur ; le constructeur et `exec` arrivent en R4b.

**Files :**
- Modify : `src/web/js/value.hpp` (`CellKind::Regex`), `src/web/js/object.hpp` (`class Regex`),
  `src/web/js/heap.hpp/.cpp` (`new_regex`, `new_regex_literal`, `new_chunk`, les deux `switch`),
  `src/web/js/chunk.hpp/.cpp` (`motifs`, désassemblage de `NewRegex`), `src/web/js/opcode.hpp`
  (`NewRegex` EN FIN), `src/web/js/compiler.cpp` (`AstKind::Regex`, l.450-453),
  `src/web/js/vm.hpp/.cpp`, `src/web/js/natives_object.cpp` (`Object.prototype.toString`),
  `src/web/js/js.hpp` (`regexp.hpp`), `src/web/js/regex/regex.hpp` (retirer l'orpheline de
  `regex_compile`)
- Create : `src/web/js/regexp.hpp`, `src/web/js/regexp.cpp`, `tests/test_web_js_regexp.cpp`
- Modify (test) : `tests/test_web_js.cpp:343-351` (le cas du refus, RÉÉCRIT)

**Interfaces :**
- Consumes : `regex_compile`, `RegexProgram` (R1) ; `Box`, `CellKind::Box` (11a) ; `Vm::atome`,
  l'énumération `Atome` publique (11c — nées là, avec leur premier appelant) ; `new_chunk` à cinq
  paramètres (12a) ; `Obj::reserve_own`, `add_own` (phase A).
- Produces (neuves) : `CellKind::Regex`, `class Regex` (`program()`), `Heap::new_regex`,
  `Heap::new_regex_literal`, `Chunk::motifs`, `Op::NewRegex`, `Intrinsics::regexp_proto`,
  `regexp_instancier`, les atomes `kLastIndex kSource kGlobal kIgnoreCase kMultiline kIndex kInput`.

```cpp
// value.hpp -- la ligne de l'énumération, SEULE modifiée (Box : 11a) :
enum class CellKind : uint8_t { Str, Env, Obj, Arr, Chunk, Fun, Args, Box, Regex };
```

```cpp
// object.hpp -- en tête : #include <memory> et #include "web/js/regex/regex.hpp" ;
// `class Chunk;` est déjà déclarée plus bas (avant Fun) : la REMONTER avant Regex.
// APRÈS la classe Box (11a) :

// UNE EXPRESSION RÉGULIÈRE (§6.2, §11.6). Un Obj ORDINAIRE pour ses propriétés --
// source, global, ignoreCase, multiline, lastIndex sont des propriétés PROPRES de
// DONNÉES (ES5.1 §15.10.7), posées par regexp_instancier() -- plus un programme.
// ⚠️ LE PROGRAMME N'EST PAS UNE CELLULE (décision n° 3) : celui d'un LITTÉRAL
// appartient au Chunk qui l'a compilé -- la cellule l'EMPRUNTE et TRACE ce Chunk,
// sans quoi un littéral rendu par une fonction pendrait après la collecte de son
// script ; celui de `new RegExp` est POSSÉDÉ, et CHARGÉ au tas à octets().
class Regex final : public Obj {
 public:
  [[nodiscard]] const RegexProgram& program() const { return *prog_; }

 private:
  friend class Heap;
  Regex(Obj* proto, const RegexProgram* prog, Chunk* porteur, std::unique_ptr<RegexProgram> propre)
      : Obj(CellKind::Regex, proto), prog_(prog), porteur_(porteur), propre_(std::move(propre)) {}
  ~Regex() = default;                        // privé : seul Heap détruit
  const RegexProgram* prog_;                 // JAMAIS nul : propre_.get(), ou un motif de porteur_
  Chunk* porteur_;                           // TRACÉ ; nullptr si le programme est possédé
  std::unique_ptr<RegexProgram> propre_;     // CHARGÉ à octets() ; déchargé par detruire()
};
```

```cpp
// chunk.hpp -- en tête : #include <memory> et #include "web/js/regex/regex.hpp".
// Dans Chunk, APRÈS noms_appeles (12a) :
  // LES PROGRAMMES DES LITTÉRAUX `/…/` (§8 l.855-856, §11.6) : compilés UNE fois avec
  // le script -- une erreur de motif y est une erreur PRÉCOCE (ES5.1 §7.8.5) --,
  // instanciés par `NewRegex k` à CHAQUE évaluation. CHARGÉS au scellement
  // (octets() de chacun, dans charge_), comme les quatre autres vecteurs.
  std::vector<std::unique_ptr<RegexProgram>> motifs;
```

```cpp
// heap.hpp -- dans la liste des fabriques, après new_box (11a) :
  // UNE RegExp DE `new RegExp` (§11.6) : le programme est POSSÉDÉ, et chargé à
  // octets() AVEC la cellule. nullptr au plafond (le programme est alors libéré
  // par le unique_ptr : rien n'est retenu).
  [[nodiscard]] Regex* new_regex(Obj* prototype, std::unique_ptr<RegexProgram> programme);
  // UNE RegExp D'UN LITTÉRAL : le programme `indice` de porteur->motifs, EMPRUNTÉ.
  // La cellule trace `porteur` : le Chunk -- et donc son programme et sa charge --
  // vit au moins autant qu'elle. nullptr au plafond.
  [[nodiscard]] Regex* new_regex_literal(Obj* prototype, Chunk* porteur, uint32_t indice);
// … et new_chunk, UN SIXIÈME paramètre, EN FIN (après noms_appeles de 12a) :
  [[nodiscard]] Chunk* new_chunk(std::vector<uint8_t> code, std::vector<Value> constantes,
                                 std::vector<FunctionTemplate> gabarits,
                                 std::vector<std::pair<uint32_t, uint32_t>> lignes,
                                 std::vector<std::pair<uint32_t, uint32_t>> noms_appeles = {},
                                 std::vector<std::unique_ptr<RegexProgram>> motifs = {});
```

```cpp
// opcode.hpp -- EN FIN de l'énumération (après la dernière de la phase B, CallIntrinsic
// de 12a), sa ligne EN FIN de kOpInfo, et les deux static_assert :
  // NewRegex u32 : instancie le motif u32 du Chunk COURANT. → r. (satellite R4a)
  NewRegex,
//   {"NewRegex", Operande::U32},
// static_assert(op_porte_son_nom(Op::NewRegex, "NewRegex"));   // à opérande ET dernière ligne
```

```cpp
// src/web/js/regexp.hpp -- L'OBJET RegExp (satellite R4) : la fabrique PARTAGÉE
// par l'opcode NewRegex (vm.cpp), l'intrinsèque %RegexCreate (natives_regexp.cpp,
// R4b) et le constructeur de la Vm (RegExp.prototype est lui-même une RegExp,
// ES5.1 §15.10.6).
#pragma once
#include <cstdint>
#include <memory>
#include "web/js/regex/regex.hpp"

namespace sshos::web::js {

class Vm;
class Obj;
class Chunk;
class Regex;

// Une RegExp de prototype `proto`, de programme POSSÉDÉ (`propre`, non nul) ou
// EMPRUNTÉ (`porteur`->motifs[`indice`], si `propre` est nul). Pose, DANS CET
// ORDRE (ES5.1 §15.10.7.1-.5), source, global, ignoreCase, multiline -- non
// inscriptibles, non énumérables, non configurables -- puis lastIndex = 0,
// inscriptible SEULEMENT (§12.9 : non configurable, donc jamais un accesseur).
// ⚠️ ALLOUE TOUT AVANT DE RENDRE et n'écrit que sur la cellule NEUVE : nullptr au
// plafond, rien d'observable n'a eu lieu -- l'appelant fait refus_du_tas()
// (l'opcode), native_heap_refusal() (le natif) ou naufrage_ (le constructeur).
[[nodiscard]] Regex* regexp_instancier(Vm& vm, Obj* proto, std::unique_ptr<RegexProgram> propre,
                                       Chunk* porteur, uint32_t indice);

}  // namespace sshos::web::js
```

```cpp
// vm.hpp -- Intrinsics, APRÈS boolean_proto (11a) :
  // UNE Regex de motif vide : « The RegExp prototype object is itself a regular
  // expression object » (ES5.1 §15.10.6), propriétés « as if … new RegExp() ».
  Obj* regexp_proto = nullptr;   // TRACÉ
// … l'énumération Atome (publique depuis 11c), EN FIN, avant kAtomes :
  kLastIndex, kSource, kGlobal, kIgnoreCase, kMultiline, kIndex, kInput,
// et leurs chaînes, dans le même ordre, en fin du tableau local du constructeur :
//   u"lastIndex", u"source", u"global", u"ignoreCase", u"multiline", u"index", u"input"
```

**Le piège de cette tâche, donné en entier — l'instanciation** (`src/web/js/regexp.cpp`) :

```cpp
// src/web/js/regexp.cpp -- voir regexp.hpp.
#include "web/js/regexp.hpp"
#include "web/js/vm.hpp"

namespace sshos::web::js {

Regex* regexp_instancier(Vm& vm, Obj* proto, std::unique_ptr<RegexProgram> propre, Chunk* porteur,
                         uint32_t indice) {
  Heap& h = vm.heap();
  const RegexProgram& p = propre ? *propre : *porteur->motifs[indice];
  // 1. TOUTES les allocations, dans l'ordre où un refus ne laisse rien derrière
  //    (une Str seule est un déchet ordinaire ; aucune collecte ne tombe DANS une
  //    instruction, §9.2 -- ce Str* nu ne peut pas pendre d'ici à son add_own).
  Str* source = h.new_string(p.source);
  if (source == nullptr) return nullptr;
  Regex* r = propre ? h.new_regex(proto, std::move(propre)) : h.new_regex_literal(proto, porteur, indice);
  if (r == nullptr || !r->reserve_own(h, 5)) return nullptr;
  // 2. Les écritures -- sur la cellule NEUVE seulement ; après reserve_own, add_own
  //    ne peut plus échouer faute de tas (object.hpp).
  const uint8_t fige = 0;   // ni inscriptible, ni énumérable, ni configurable
  bool ok = r->add_own(h, vm.atome(Vm::kSource), Value::string(source), fige);
  ok = ok && r->add_own(h, vm.atome(Vm::kGlobal), Value::boolean(r->program().drapeaux & kRegexGlobal), fige);
  ok = ok && r->add_own(h, vm.atome(Vm::kIgnoreCase), Value::boolean(r->program().drapeaux & kRegexIgnoreCase), fige);
  ok = ok && r->add_own(h, vm.atome(Vm::kMultiline), Value::boolean(r->program().drapeaux & kRegexMultiline), fige);
  ok = ok && r->add_own(h, vm.atome(Vm::kLastIndex), Value::number(0), kWritable);
  return ok ? r : nullptr;   // faux : impossible après reserve_own (assert en Debug)
}

}  // namespace sshos::web::js
```

**Les sites, un par un** (chacun a son cas) :
1. **`Heap`** : `new_regex` alloue la cellule (`allouer(sizeof(Regex))`, comme `new_box`) **puis**
   `charge(programme->octets())` — refusée : détruire la cellule, rendre `nullptr` ;
   `new_regex_literal` : la cellule seule. `detruire` : `octets += props_/index_ … + (propre_ ?
   propre_->octets() : 0)` ; `tracer_enfants` : la partie Obj (proto, props) **puis** `porteur_`.
   ⚠️ `-Wswitch -Werror` refuse la compilation tant que les deux branches manquent : c'est le garde.
   `new_chunk` : ajouter `Σ motifs[i]->octets()` au montant chargé et à `charge_`.
2. **`compiler.cpp:450-453`** : le refus « ⚠️ RETIRÉ PAR LE SATELLITE R4 » **disparaît**, remplacé
   par :

```cpp
    case AstKind::Regex: {
      // ES5.1 §7.8.5 : compilé ICI, une fois par script ; une erreur de motif est
      // une erreur PRÉCOCE (§16) -- le script entier ne s'exécute pas.
      auto prog = std::make_unique<RegexProgram>();
      std::u16string erreur;
      switch (regex_compile(S(n.str), S(n.a), in_, *prog, erreur)) {
        case RegexCompil::Ok: break;
        case RegexCompil::Interrompue:
          if (!echec_) { echouer(u"compilation interrompue", n.line, n.col); err_.interrupted = true; }
          return;
        case RegexCompil::Syntaxe:
          echouer(u"expression régulière invalide : " + erreur, n.line, n.col);
          return;
      }
      // CHARGÉ pendant la compilation, comme code_ (Compilation::reserver) : rendu
      // par rendre(), rechargé au scellement par new_chunk.
      if (!h_.charge(prog->octets())) {
        echouer_tas(u"script trop volumineux : ses expressions régulières dépassent le plafond mémoire du moteur");
        return;
      }
      compte_motifs_ += prog->octets();
      motifs_.push_back(std::move(prog));
      emettre_u32(Op::NewRegex, static_cast<uint32_t>(motifs_.size() - 1));
      return;
    }
```

   avec les membres `std::vector<std::unique_ptr<RegexProgram>> motifs_;` et
   `size_t compte_motifs_ = 0;` de `Compilation`, rendus par `rendre()` **exactement** comme
   `compte_code_` (lire `rendre()` et le destructeur : la symétrie est celle du `~Heap`), et
   `std::move(motifs_)` en sixième argument de `new_chunk` (compiler.cpp:1413). ⚠️ `S(n.a)` : les
   drapeaux sont un **indice de chaîne** (`ast.hpp:25`), comme le corps.
3. **`vm.cpp`, `NewRegex`** (patron de `Const` pour lire l'opérande) :
   `Regex* r = regexp_instancier(*this, intr_.regexp_proto, nullptr, trames_.back().chunk, k);`
   `nullptr` → `refus_du_tas()` (aucun effet visible : rejouable) ; sinon empiler `Value::object(r)`.
4. **Le constructeur de la Vm** : après `object_proto` et les atomes, **avant** `installer_natifs()`
   et l'amorce — compiler `""` (une `Interrupt` locale sans source), puis
   `intr_.regexp_proto = regexp_instancier(*this, intr_.object_proto, std::move(prog), nullptr, 0)` ;
   `nullptr` → `naufrage_`. Le tracer dans `trace_roots`.
5. **`nat_object_proto_to_string`** (11b) : une `Regex` → « RegExp ».
6. **`chunk.cpp`** : `disassemble_for_tests` écrit `NewRegex 0`.
7. **`tests/test_web_js.cpp:343-351`** : `web_js_compile_a_regexp_literal_is_refused_by_name_until_the_satellite`
   est **réécrit** (rupture planifiée, le dire au rapport) en
   `web_js_compile_a_regexp_literal_compiles_to_new_regex` : `dis(h, u"var r = /a/g;")` contient
   `"NewRegex 0"`, et `var r = /(/;` échoue avec un message qui commence par « expression
   régulière invalide » en ligne 1, colonne 9.

- [ ] **Step 1 : les cas** (`tests/test_web_js_regexp.cpp`, fichier neuf) :

```cpp
// L'OBJET RegExp ET LES FORMES À MOTIF, PAR LA MACHINE (satellite RegExp, R4a à
// R5 ; §11.6, §12.9). N'inclut que harness.hpp et js_eval.hpp. ⚠️ ES5.1, PAS
// ES2015 : là où Node rend autre chose, le cas le dit en commentaire.
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web;
using namespace sshos::web::js;
using jstest::ev;
using jstest::ev_err;

namespace {
// La valeur d'un global, lue en DONNÉES (aucun JS) : pour regarder un objet EN VOL.
Value global_de(Vm& vm, Heap& h, std::u16string_view nom) {
  const Property* p = vm.global()->find_own(h.intern(nom));
  return p ? p->value : Value();
}
// Un tableau en texte, SANS Array.prototype (12c peut ne pas être livrée) : U pour undefined.
constexpr char16_t kJ[] =
    u"function j(a){ if (a === null) return 'null'; var s = ''; for (var i = 0; i < a.length; i++)"
    u" s += (i ? '|' : '') + (a[i] === undefined ? 'U' : a[i]); return s } ";
}  // namespace

TEST(web_js_regexp_a_literal_is_an_object_of_class_regexp) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"typeof /a/ + Object.prototype.toString.call(/a/)"), std::string("object[object RegExp]"));
  CHECK_EQ(ev(vm, u"var k = ''; for (var p in /a/g) k += p; k"), std::string(""));
  CHECK_EQ(ev(vm, u"var r = /a\\/b[/]/gim; r.source + '|' + r.global + r.ignoreCase + r.multiline + r.lastIndex"),
           std::string("a\\/b[/]|truetruetrue0"));
}

// ES5.1 §7.8.5 et annexe E : un objet NEUF à chaque évaluation -- et le MÊME
// programme (§11.6 : « deux évaluations partagent le programme, jamais l'état »).
TEST(web_js_regexp_each_evaluation_of_a_literal_creates_a_new_object_sharing_the_program) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(){ return /a/g } var r1 = f(); r1.lastIndex = 3; '' + (f() !== f()) + f().lastIndex"),
           std::string("true0"));
  REQUIRE(ev(vm, u"var a = f(), b = f(); 0") == "0");
  const Value a = global_de(vm, h, u"a"), b = global_de(vm, h, u"b");
  REQUIRE(a.is_object() && b.is_object());
  REQUIRE(a.as_obj()->cell_kind() == CellKind::Regex);
  CHECK(a.as_obj() != b.as_obj());
  CHECK(&static_cast<Regex*>(a.as_obj())->program() == &static_cast<Regex*>(b.as_obj())->program());
}

// ES5.1 §7.8.5 (dernière phrase) et §16 : l'erreur d'un littéral est PRÉCOCE.
TEST(web_js_regexp_an_invalid_literal_is_an_early_error) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"var x = 1; /(/").rfind("SyntaxError: expression régulière invalide : `(` non fermée", 0), 0u);
  CHECK_EQ(ev(vm, u"typeof x"), std::string("undefined"));   // RIEN n'a tourné
  CHECK_EQ(ev_err(vm, u"/a/u"), std::string("SyntaxError: expression régulière invalide : drapeau inconnu `u`"));
  CHECK_EQ(ev(vm, u"var r = 'non'; try { eval('/[b-a]/') } catch (e) { r = e instanceof SyntaxError } r"),
           std::string("true"));
}

// DÉCISION n° 6 : l'analyseur tranche DÉJÀ division/motif (phase A). Témoins de
// non-régression : les lectures de DIVISION sont vertes avant cette tâche (le dire).
TEST(web_js_regexp_the_parser_tells_a_slash_from_a_pattern) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = 8, b = 2, c = 2; a / b / c"), std::string("2"));
  CHECK_EQ(ev(vm, u"var x = /=/; x.source"), std::string("="));
  CHECK_EQ(ev(vm, u"var g = 2; (g)/2/1"), std::string("1"));
  CHECK_EQ(ev(vm, u"({}) / 2"), std::string("NaN"));
  CHECK_EQ(ev(vm, u"{}/a/g.source"), std::string("a"));                       // un BLOC, puis un motif
  // Une ligne qui COMMENCE par `/` continue l'expression : pas d'ASI (ES5.1 §7.9.2).
  CHECK_EQ(ev(vm, u"var x = 4, g = { exec: function(){ return 2 } }; var a = 8\n/x/g.exec('x'); a"), std::string("1"));
  CHECK_EQ(ev(vm, u"(function(){ return /b/ })().source"), std::string("b"));
}

// §12.9 et ES5.1 §15.10.7 : les attributs des propriétés d'une instance.
TEST(web_js_regexp_the_instance_properties_have_es51_attributes) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var d = Object.getOwnPropertyDescriptor(/a/, 'lastIndex'); '' + d.writable + d.enumerable + d.configurable"),
           std::string("truefalsefalse"));
  // ES5.1 : `source` est une propriété PROPRE de données (ES2015 en fait un accesseur
  // de RegExp.prototype : Node lève ici).
  CHECK_EQ(ev(vm, u"var d = Object.getOwnPropertyDescriptor(/a/, 'source'); '' + d.writable + d.enumerable + d.configurable"),
           std::string("falsefalsefalse"));
  CHECK_EQ(ev(vm, u"var r = /a/g; r.source = 'b'; r.global = false; r.source + r.global"), std::string("atrue"));
  // ES5.1 : `source` est propre et non configurable (Node : un accesseur hérité, delete rend true).
  CHECK_EQ(ev(vm, u"'' + delete /a/.lastIndex + delete /a/.source"), std::string("falsefalse"));
}

// ES5.1 §15.10.6 : « The RegExp prototype object is itself a regular expression
// object » (ES2015 l'a changé en objet ordinaire : Node rend [object Object]).
TEST(web_js_regexp_the_prototype_is_itself_a_regexp) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var P = Object.getPrototypeOf(/a/); Object.prototype.toString.call(P) + P.source + P.global + P.lastIndex"),
           std::string("[object RegExp](?:)false0"));
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf(Object.getPrototypeOf(/a/)) === Object.prototype"), std::string("true"));
}

// Le CHUNK TRACÉ (décision n° 3) : un littéral qui survit à son script garde son
// programme. Sans la trace de porteur_, ASan rapporte une lecture après libération.
TEST(web_js_regexp_cells_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  REQUIRE(ev(vm, u"var garde = eval('/x+y/gi'); 0") == "0");
  for (int i = 0; i < 20; ++i) REQUIRE(ev(vm, u"var t = []; for (var k = 0; k < 5; k++) t[k] = /z/; t.length") == "5");
  const Value g = global_de(vm, h, u"garde");
  REQUIRE(g.is_object() && g.as_obj()->cell_kind() == CellKind::Regex);
  CHECK(static_cast<Regex*>(g.as_obj())->program().source == u"x+y");
  CHECK(h.collections_for_tests() > 100);
}
```

- [ ] **Step 2 : rouge.** **Step 3 : implémenter**, dans cet ordre : `CellKind::Regex` (constater que
  `heap.cpp` ne compile plus), la classe et les fabriques, `Chunk::motifs`, `NewRegex`, le
  compilateur, `regexp.cpp`, la Vm. **Step 4 : Release ET Debug** ; le cas réécrit de
  `test_web_js.cpp` et la torture complète de la phase A
  (`web_js_vm_runs_its_campaign_under_gc_torture`).
- [ ] **Step 5 : discrimination.** (a) Mettre en cache la cellule d'un littéral dans le `Chunk` (un
  objet par littéral, ES3) : le cas d'identité rougit. (b) Ne pas tracer `porteur_` : le cas de
  torture **doit** rapporter sous ASan (le dire s'il ne le fait pas : la sonde serait aveugle).
  (c) Compiler le motif à l'**évaluation** (dans `NewRegex`) au lieu de la compilation : `typeof x`
  rend `number` — rouge. (d) Poser `lastIndex` avec `kDefaultData` : les attributs rougissent.
  (e) Retirer `charge(prog->octets())` du compilateur : écrire un cas sous
  `set_limits_for_tests` où un script de mille littéraux distincts doit refuser par le tas — le
  dire s'il passe sans (la charge serait alors invisible).
- [ ] **Step 6 : vérifications.** Noms neufs (`Regex` comme classe — `grep -rnw Regex src/ | grep -v
  '^src/web/js/'` → 0 —, `program`, `new_regex`, `new_regex_literal`, `motifs`, `NewRegex`,
  `regexp_proto`, `regexp_instancier`, `kLastIndex`, `kSource`, `kGlobal`, `kIgnoreCase`,
  `kMultiline`, `kIndex`, `kInput`) ; la mention d'orpheline de `regex_compile` **retirée** de
  `regex.hpp` (elle a son appelant : le compilateur) ; `hermeticite.py`, `couches.py --strict` ;
  commande n° 3 du §25.3 sur `regexp.cpp.o`.
- [ ] **Step 7 : commit** — `feat(js): la cellule Regex et les litteraux /.../, un objet neuf par evaluation`.

---

### Task R4b : `RegExp`, `exec`, `test`, `toString` — `lastIndex` écrit APRÈS l'appariement

**Pourquoi** (§11.5, §12.9, décisions n° 1 et 11) : `exec` est l'endroit où l'abandon-et-rejeu doit
être **sûr**, et où un `lastIndex` à valeur objet exécute du JavaScript ; le constructeur est celui
qui compile un motif construit **à l'exécution** (§11.3 : « `new RegExp(new Array(1e6).join("("))`
tient dans un script de quarante octets »).

**Files :** Create `src/web/js/natives_regexp.cpp` ; Modify `src/web/js/native.hpp`,
`src/web/js/vm.hpp/.cpp`, `src/web/js/builtins_boot.cpp`, `src/web/js/regex/regex.hpp` (retirer
l'orpheline de `regex_search`), `tests/test_web_js_regexp.cpp`.

**Interfaces :**
- Consumes : `NativeEntry`, `Porteur`, `Verif`, `native_value`, `native_heap_refusal` (11b) ;
  `native_throw` (11c) ; `Obj::set_own_value` (12a — née là, avec `%Install`) ; `%Install`,
  `%ThrowTypeError`, `%ToString`, `%ToInteger`, la syntaxe `%nom` et `mark_bootstrap_constructor`
  (12a) ; `regexp_instancier` (R4a) ; `regex_search` (R2).
- Produces (neuves) : `Porteur::RegExpProto`, `Verif::RegExp`, les `NativeId`
  `RegExpProtoToString`, `IntrIsRegExp`, `IntrIsConstructCall`, `IntrInstallRegExp`,
  `IntrRegexCreate`, `IntrRegexExecRaw` ; `Vm::current_call_constructs`, `Vm::regex_step_budget`,
  `Vm::set_regex_step_budget_for_tests`.

```cpp
// native.hpp -- Porteur : RegExpProto EN FIN, avant kCount ; sa ligne EN FIN de
// kNomsDePorteurs : {u"RegExpProto", u"RegExp.prototype"}.
// Verif : RegExp EN FIN -- « exige une expression régulière » (nom_de_verif, vm.cpp).
// NativeId, EN FIN avant kCount, et leurs lignes EN FIN de kNatives :
  RegExpProtoToString,    // ES5.1 §15.10.6.4
  IntrIsRegExp,           // %IsRegExp(x) : [[Class]] "RegExp" -- ne lit AUCUNE propriété
  IntrIsConstructCall,    // %IsConstructCall() : la trame courante a été poussée par `new`
  IntrInstallRegExp,      // %InstallRegExp(f) : le constructeur (amorce seulement)
  IntrRegexCreate,        // %RegexCreate(P, F) : P et F DÉJÀ des chaînes
  IntrRegexExecRaw,       // %RegexExecRaw(R, S, i, mode) : §15.10.6.2 étapes 6 à 15

Completion nat_regexp_proto_to_string(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_intr_is_regexp(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_intr_is_construct_call(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_intr_install_regexp(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_intr_regex_create(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_intr_regex_exec_raw(Vm&, const Value&, const Value*, size_t, Interrupt&);

  {NativeId::RegExpProtoToString, Porteur::RegExpProto, u"toString", nat_regexp_proto_to_string, nullptr, 0,
   Verif::RegExp, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrIsRegExp, Porteur::Intrinseque, u"IsRegExp", nat_intr_is_regexp, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrIsConstructCall, Porteur::Intrinseque, u"IsConstructCall", nat_intr_is_construct_call, nullptr, 0,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrInstallRegExp, Porteur::Intrinseque, u"InstallRegExp", nat_intr_install_regexp, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrRegexCreate, Porteur::Intrinseque, u"RegexCreate", nat_intr_regex_create, nullptr, 2,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrRegexExecRaw, Porteur::Intrinseque, u"RegexExecRaw", nat_intr_regex_exec_raw, nullptr, 4,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
```

```cpp
// vm.hpp -- partie PUBLIQUE :
  // %IsConstructCall (satellite R4b) : la trame COURANTE -- celle de la fonction
  // d'amorce qui exécute le CallIntrinsic -- a-t-elle été poussée par `new` ?
  // ES5.1 §15.10.3.1 (appel) et §15.10.4.1 (new) ne diffèrent que par là. Pure lecture.
  [[nodiscard]] bool current_call_constructs() const {
    return !trames_.empty() && trames_.back().retour == RetourVers::Construit;
  }
  // LE BUDGET DE PAS D'UN APPARIEMENT (§11.4) : kMaxBacktrackSteps en production.
  [[nodiscard]] uint64_t regex_step_budget() const { return budget_motifs_; }
  void set_regex_step_budget_for_tests(uint64_t n) { budget_motifs_ = n; }
// partie PRIVÉE :
  uint64_t budget_motifs_ = kMaxBacktrackSteps;
```

  Et dans le constructeur, `porteurs_[Porteur::RegExpProto] = intr_.regexp_proto` avant
  `installer_natifs()`. Dans `verifie()` : `Verif::RegExp` → `v.is_object() &&
  v.as_obj()->cell_kind() == CellKind::Regex` ; `nom_de_verif` → « une expression régulière ».

**L'amorce — donnée EN ENTIER** (dans l'IIFE de `builtins_boot.cpp`, après les erreurs) :

```js
  // --- RegExp (satellite R4b ; ES5.1 §15.10.3-.4, §15.10.6.2-.3) ---------------
  // §15.10.4.1 : un motif RegExp ET des drapeaux -> TypeError ; sinon P PUIS F,
  // undefined -> '' (PAS 'undefined'). source, global… d'une RegExp sont des
  // données NON CONFIGURABLES et NON INSCRIPTIBLES (§15.10.7) : les lire ici ne
  // peut exécuter aucun JavaScript.
  function regexpDepuis(pattern, flags) {
    var P, F;
    if (%IsRegExp(pattern)) {
      if (flags !== void 0) %ThrowTypeError('new RegExp : un motif RegExp n’accepte pas de drapeaux');
      P = pattern.source;
      F = (pattern.global ? 'g' : '') + (pattern.ignoreCase ? 'i' : '') + (pattern.multiline ? 'm' : '');
    } else {
      P = pattern === void 0 ? '' : %ToString(pattern);
      F = flags === void 0 ? '' : %ToString(flags);
    }
    return %RegexCreate(P, F);
  }
  // §15.10.3.1 : APPELÉ (pas par new) sur une RegExp sans drapeaux, il la rend ELLE-MÊME.
  %InstallRegExp(function (pattern, flags) {
    if (!%IsConstructCall() && %IsRegExp(pattern) && flags === void 0) return pattern;
    return regexpDepuis(pattern, flags);
  });
  // §15.10.6.2, DANS CET ORDRE : R (étape 1, TypeError), ToString(string) (étape
  // 2), ToInteger(lastIndex) (étapes 4-5) -- qui exécute du JavaScript si
  // lastIndex VAUT un objet (il est inscriptible : décision n° 1). Le C++ fait le
  // reste. ⚠️ C'EST CETTE FONCTION, jamais la propriété `exec`, que match et
  // replace appellent (R5 : « the standard built-in function »).
  function exec(R, string, mode) {
    if (!%IsRegExp(R)) %ThrowTypeError(mode ? 'RegExp.prototype.test exige une expression régulière'
                                            : 'RegExp.prototype.exec exige une expression régulière');
    var S = %ToString(string);
    return %RegexExecRaw(R, S, %ToInteger(R.lastIndex), mode);
  }
  %Install('RegExpProto', 'exec', function (string) { return exec(this, string, 0); }, 1);
  %Install('RegExpProto', 'test', function (string) { return exec(this, string, 1); }, 1);
```

  ⚠️ **Et deux refus TEMPORAIRES dans les habillages de 12b** (décision n° 7 ; sans cas, par la
  règle du plan B) — en première ligne de `split` et de `replace` :

```js
    // ⚠️ RETIRÉ PAR LA TÂCHE R5 DU SATELLITE : sans lui, %ToString changerait une
    // RegExp en "/…/" et rendrait un résultat plausible et faux (§11.1).
    if (%IsRegExp(separator)) %ThrowTypeError('String.prototype.split : la forme à motif arrive avec la tâche R5 du satellite RegExp');
```

  (et le jumeau sur `searchValue` dans `replace`).

**Le natif porteur, donné EN ENTIER** (`natives_regexp.cpp`) — c'est lui qui tient « `lastIndex`
APRÈS » :

```cpp
// %RegexExecRaw(R, S, i, mode) -- ES5.1 §15.10.6.2, étapes 6 à 15 ; mode 0 : exec
// (le tableau), 1 : test (le booléen). R est une RegExp, S une chaîne, i un nombre
// DÉJÀ entier (l'habillage a fait ToString et ToInteger, dans l'ordre de la norme).
// ⚠️ L'ORDRE EST LA SÛRETÉ (§11.5) : (1) apparier -- pur, rejouable ; (2) TOUTES les
// allocations ; (3) SEULE écriture sur un objet préexistant : lastIndex, À LA FIN.
// Un Interrupted rendu en (1) n'a RIEN écrit : CallIntrinsic se rejoue en entier.
Completion nat_intr_regex_exec_raw(Vm& vm, const Value&, const Value* argv, size_t, Interrupt& in) {
  if (!argv[0].is_object() || argv[0].as_obj()->cell_kind() != CellKind::Regex || !argv[1].is_string())
    return native_throw(vm, ErrorKind::TypeError, u"%RegexExecRaw : usage interne");
  Regex* R = static_cast<Regex*>(argv[0].as_obj());
  const Str* S = argv[1].as_str();
  const RegexProgram& p = R->program();
  const bool global = (p.drapeaux & kRegexGlobal) != 0;
  const bool test = argv[3].is_number() && argv[3].as_number() == 1;
  const double i = global ? argv[2].as_number() : 0;                  // étapes 6-7
  const double longueur = static_cast<double>(S->length());
  // lastIndex est TOUJOURS une propriété propre (non configurable : jamais supprimée).
  Property* li = R->find_own(vm.atome(Vm::kLastIndex));
  // [[Put]](…, true) (étapes 9.a et 11) : non inscriptible -> TypeError (Object.freeze, ou
  // defineProperty {writable: false}, que §8.12.9 permet sur une non-configurable).
  auto peut_ecrire = [&] { return (li->flags & kWritable) != 0; };
  const Value rien = test ? Value::boolean(false) : Value::null();
  if (i < 0 || i > longueur) {                                         // étape 9.a
    if (!peut_ecrire()) return native_throw(vm, ErrorKind::TypeError, u"lastIndex n'est pas inscriptible");
    R->set_own_value(li, Value::number(0));
    return native_value(rien);
  }
  std::vector<int32_t> caps;
  switch (regex_search(p, S->view(), static_cast<size_t>(i), S->length(), in, vm.regex_step_budget(), caps)) {
    case RegexIssue::Interrompu: {
      Completion c;
      c.kind = Completion::Kind::Interrupted;    // RIEN n'a été écrit (Global Constraints)
      return c;
    }
    case RegexIssue::BudgetEpuise:
      return native_throw(vm, ErrorKind::Error, u"expression régulière : budget de retour arrière épuisé");
    case RegexIssue::PilePleine:
      return native_throw(vm, ErrorKind::Error, u"expression régulière : pile de retour arrière pleine");
    case RegexIssue::PasTrouve:                                        // étape 9.a, MÊME sans g (ES5.1)
      if (!peut_ecrire()) return native_throw(vm, ErrorKind::TypeError, u"lastIndex n'est pas inscriptible");
      R->set_own_value(li, Value::number(0));
      return native_value(rien);
    case RegexIssue::Trouve: break;
  }
  if (global && !peut_ecrire()) return native_throw(vm, ErrorKind::TypeError, u"lastIndex n'est pas inscriptible");
  Value resultat = Value::boolean(true);
  if (!test) {
    // 2. ALLOUER : le tableau (prototype Array.prototype), une Str par capture
    //    définie, `index` et `input` (étapes 13-15). Tout sur des cellules NEUVES.
    Heap& h = vm.heap();
    Arr* A = h.new_array(vm.intrinsics().array_proto);
    if (A == nullptr || !A->reserve_own(h, 2)) return native_heap_refusal();
    for (size_t k = 0; k < caps.size(); k += 2) {
      Value v;
      if (caps[k] >= 0) {
        Str* s = h.new_string(S->view().substr(static_cast<size_t>(caps[k]), static_cast<size_t>(caps[k + 1] - caps[k])));
        if (s == nullptr) return native_heap_refusal();
        v = Value::string(s);
      }
      if (!A->put_index(h, static_cast<uint32_t>(k / 2), v)) return native_heap_refusal();
    }
    if (!A->add_own(h, vm.atome(Vm::kIndex), Value::number(caps[0]), kDefaultData) ||
        !A->add_own(h, vm.atome(Vm::kInput), argv[1], kDefaultData))
      return native_heap_refusal();
    resultat = Value::object(A);
  }
  // 3. LA SEULE ÉCRITURE SUR UN OBJET PRÉEXISTANT, LA DERNIÈRE (étape 11).
  if (global) R->set_own_value(li, Value::number(caps[1]));
  return native_value(resultat);
}
```

  (⚠️ `put_index` d'un indice suivant sur un `Arr` neuf : la partie dense, jamais une écriture de
  champ — la contrainte grep du plan B sur `dense()[…] =` tient. Si `Completion` n'a pas de
  fabrique pour `Interrupted`, utiliser celle que 11e pose pour les natifs qui bouclent — lire
  `natives_string.cpp`, `indexOf` (plan B 11e), et le dire.)

  Les autres, en une ligne chacun : **`nat_intr_regex_create`** — préconditions (deux chaînes, sinon
  `TypeError` « usage interne ») ; `regex_compile` dans un `std::make_unique<RegexProgram>()` :
  `Interrompue` → `Interrupted` (rien d'écrit), `Syntaxe` → `native_throw(SyntaxError, u"expression
  régulière invalide : " + erreur)` ; puis `regexp_instancier(vm, regexp_proto, std::move(prog),
  nullptr, 0)`, `nullptr` → `native_heap_refusal()`. **`nat_regexp_proto_to_string`** (§15.10.6.4) :
  `"/" + source + "/"` puis `g`, `i`, `m` dans cet ordre, lus sur le **programme** (les propriétés
  sont non inscriptibles et non configurables : c'est la même valeur). **`nat_intr_is_regexp`** : le
  test de `CellKind`, aucune propriété lue. **`nat_intr_is_construct_call`** :
  `vm.current_call_constructs()`. **`nat_intr_install_regexp(f)`** (amorce seulement) : ALLOUER
  d'abord (`reserve_own` sur le global, `f`, `regexp_proto`), puis `global.RegExp = f`
  (`kWritable | kConfigurable`, ES5.1 §15), `f.prototype = regexp_proto` (drapeaux **0**, ES5.1
  §15.10.5.1), `regexp_proto.constructor = f` (`kWritable | kConfigurable`, §15.10.6.1),
  `f->mark_bootstrap_constructor()`. Sa `length` vaut déjà 2 (deux paramètres, `creer_fonction`).

- [ ] **Step 1 : les cas** (ajoutés à `tests/test_web_js_regexp.cpp`) :

```cpp
TEST(web_js_regexp_exec_returns_index_input_and_captures) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var m = /(a)|b/.exec('xb'); m.length + ',' + m.index + ',' + m.input + ',' + (m[1] === undefined) + ',' + m[0]"),
           std::string("2,1,xb,true,b"));
  CHECK_EQ(ev(vm, u"var r = /a/g; var s = 'aXa'; var t = '' + r.exec(s).index + r.lastIndex;"
                  u" t += r.exec(s).index + '' + r.lastIndex; t += r.exec(s) + '' + r.lastIndex; t"),
           std::string("0123null0"));
  CHECK_EQ(ev(vm, u"/a/.test('cat') + ',' + /^a/.test('cat')"), std::string("true,false"));
  // L'ordre de 11c (indices d'abord) ; Node ajoute `groups` (ES2018).
  CHECK_EQ(ev(vm, u"var k = ''; for (var p in /(a)/.exec('a')) k += p + ','; k"), std::string("0,1,index,input,"));
}

// ES5.1 §15.10.6.2, étape par étape -- TROIS écarts avec ES2015 (Node) ici, dits un par un.
TEST(web_js_regexp_exec_follows_es51_for_last_index) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var r = /a/; r.lastIndex = 5; r.exec('xa').index + ',' + r.lastIndex"), std::string("1,5"));
  // Étape 9.a : un échec écrit lastIndex = 0 MÊME SANS g (ES2015 : Node laisse 5).
  CHECK_EQ(ev(vm, u"var r = /a/; r.lastIndex = 5; r.exec('b'); r.lastIndex"), std::string("0"));
  CHECK_EQ(ev(vm, u"var r = /a/g; r.lastIndex = 9; r.exec('a') + ',' + r.lastIndex"), std::string("null,0"));
  // i < 0 : null et 0 (ES2015 fait ToLength(-1) = 0 : Node rend "a,1").
  CHECK_EQ(ev(vm, u"var r = /a/g; r.lastIndex = -1; r.exec('a') + ',' + r.lastIndex"), std::string("null,0"));
  CHECK_EQ(ev(vm, u"var r = /a/g; r.lastIndex = 1.9; r.exec('aa').index"), std::string("1"));
  // L'ORDRE : ToString(string) (étape 2) AVANT ToInteger(lastIndex) (étape 5), qui
  // exécute valueOf -- même sans g (étape 5 précède l'étape 7).
  CHECK_EQ(ev(vm, u"var log = ''; var r = /a/; r.lastIndex = { valueOf: function(){ log += 'v'; return 0 } };"
                  u" r.exec({ toString: function(){ log += 's'; return 'a' } }); log"), std::string("sv"));
  // RegExp.prototype EST une RegExp (ES5.1 §15.10.6 ; Node lève).
  CHECK_EQ(ev(vm, u"RegExp.prototype.exec.call(RegExp.prototype, 'z')[0] === ''"), std::string("true"));
}

TEST(web_js_regexp_exec_and_to_string_check_their_receiver) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"RegExp.prototype.exec.call({}, 'a')"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"RegExp.prototype.test.call(null, 'a')"), std::string("THROW"));       // this BRUT
  CHECK_EQ(ev(vm, u"RegExp.prototype.toString.call({})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"/a\\/b/g.toString() + RegExp.prototype.toString.call(/x/im) + RegExp.prototype"),
           std::string("/a\\/b/g/x/im/(?:)/"));
}

TEST(web_js_regexp_the_constructor_follows_15_10_3_and_15_10_4) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"String(new RegExp('a\\nb')) + '|' + new RegExp('/').source + '|' + new RegExp('').source"),
           std::string("/a\\nb/|\\/|(?:)"));
  CHECK_EQ(ev(vm, u"new RegExp('a', 'gi').global + ',' + new RegExp(undefined).source + ',' + RegExp('x').source"),
           std::string("true,(?:),x"));
  CHECK_EQ(ev(vm, u"var r = /a/g; (RegExp(r) === r) + ',' + (new RegExp(r) === r) + ',' + new RegExp(r).global"),
           std::string("true,false,true"));
  CHECK_EQ(ev(vm, u"var log = ''; new RegExp({ toString: function(){ log += 'p'; return 'a' } },"
                  u" { toString: function(){ log += 'f'; return 'g' } }); log"), std::string("pf"));
  CHECK_EQ(ev(vm, u"RegExp.length + ',' + (RegExp.prototype.constructor === RegExp) + ',' + (/a/.constructor === RegExp)"),
           std::string("2,true,true"));
  CHECK_EQ(ev(vm, u"var d = Object.getOwnPropertyDescriptor(RegExp, 'prototype'); '' + d.writable + d.enumerable + d.configurable"),
           std::string("falsefalsefalse"));
  CHECK_EQ(ev_err(vm, u"new RegExp('(')").rfind("SyntaxError: expression régulière invalide", 0), 0u);
  CHECK_EQ(ev_err(vm, u"new RegExp('a', 'gg')").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(ev_err(vm, u"new RegExp('a', 'u')").rfind("SyntaxError", 0), 0u);     // ES5.1 (Node accepte)
  CHECK_EQ(ev_err(vm, u"new RegExp(/a/g, 'i')").rfind("TypeError", 0), 0u);      // ES5.1 (Node rend /a/i)
}

// Review Focus n° 1 : PAR new RegExp, un motif construit à l'exécution.
TEST(web_js_regexp_the_constructor_refuses_huge_and_deep_patterns_by_name) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"var s = '('; while (s.length < 100000) s += s; new RegExp(s)"),
           std::string("SyntaxError: expression régulière invalide : motif trop long (65536 unités au plus)"));
  CHECK_EQ(ev_err(vm, u"var s = '('; while (s.length < 512) s += s; new RegExp(s)")
               .rfind("SyntaxError: expression régulière invalide : imbrication de groupes trop profonde (256", 0), 0u);
}

// §12.9, la ligne lastIndex : non configurable, donc JAMAIS un accesseur.
TEST(web_js_regexp_last_index_is_a_load_bearing_attribute) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"Object.defineProperty(/a/, 'lastIndex', { get: function(){ return 0 } })"), std::string("THROW"));
  // §8.12.9 permet writable: true -> false sur une non configurable ; alors le
  // [[Put]](…, true) d'exec lève (étape 11).
  CHECK_EQ(ev(vm, u"var r = /a/g; Object.defineProperty(r, 'lastIndex', { writable: false }); var t;"
                  u" try { r.exec('a') } catch (e) { t = e instanceof TypeError } t"), std::string("true"));
}

// §11.4 : le budget nommé -- une Error VISIBLE, rattrapable, et la main rendue.
TEST(web_js_regexp_catastrophic_backtracking_is_a_named_error) {
  Heap h;
  Vm vm(h);
  vm.set_regex_step_budget_for_tests(200000);
  REQUIRE(ev(vm, u"var s = ''; for (var i = 0; i < 30; i++) s += 'a'; s.length") == "30");
  CHECK_EQ(ev_err(vm, u"/(a*)*b/.test(s)"), std::string("Error: expression régulière : budget de retour arrière épuisé"));
  CHECK_EQ(ev(vm, u"var t; try { /(a+)+b/.test(s) } catch (e) { t = e instanceof Error } t"), std::string("true"));
  CHECK_EQ(ev(vm, u"/(a+)+b/.test('aaab')"), std::string("true"));
}

// LE CAS QUE LA SPEC NOMME (§11.5). Un appariement coupé par un Stop REPART DU MÊME
// INDEX : lastIndex n'a pas bougé pendant le vol. `(a+)+c` échoue en ~2^18 pas à la
// position 0, PUIS `a` y réussit : un exec qui aurait avancé lastIndex en route
// repartirait de 1 et rendrait "1,2".
TEST(web_js_regex_an_interrupted_match_restarts_from_the_same_index) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var s = 'a'; while (s.length < 18) s += 'a'; s += 'b'; var r = /(a+)+c|a/g; 0") == "0");
  int appels = 0;
  Interrupt in([&] { return ++appels >= 2; });
  Completion c = vm.eval(u"var m = r.exec(s); m.index + ',' + r.lastIndex", in);
  REQUIRE(c.kind == Completion::Kind::Interrupted);
  // EN VOL : lastIndex, lu en DONNÉES, vaut toujours 0 (§11.5 : écrit APRÈS).
  const Value r = global_de(vm, h, u"r");
  REQUIRE(r.is_object());
  CHECK_EQ(jstest::texte(r.as_obj()->find_own(h.intern(u"lastIndex"))->value), std::string("0"));
  Interrupt suite;
  c = vm.resume(suite);
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(jstest::texte(c.value), std::string("0,1"));
}

TEST(web_js_regexp_natives_survive_the_gc_torture_and_interruptions) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  int appels = 0;
  Interrupt in([&] { return (++appels % 2) == 0; });
  Completion c = vm.eval(u"var n = 0; for (var i = 0; i < 20; i++) { var m = new RegExp('(b)(c)?', 'g').exec('abcab' + i);"
                         u" n += m.index + m[1].length + (m[2] === undefined ? 0 : 1) } n", in);
  for (int k = 0; c.kind == Completion::Kind::Interrupted && k < 100000; ++k) {
    Interrupt suite([&] { return (++appels % 2) == 0; });
    c = vm.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(c.value.as_number(), 20.0 * (1 + 1 + 1));
}
```

- [ ] **Step 2 : rouge.** **Step 3 : implémenter.** **Step 4 : Release ET Debug, et la suite
  ENTIÈRE** (le constructeur de la Vm pose un porteur de plus et l'amorce trois fonctions de plus :
  relever le coût de construction d'une Vm avant/après, dix passes, min et max, `/proc/loadavg`).
- [ ] **Step 5 : discrimination.** (a) Dans `exec` de l'amorce, lire `R.lastIndex` APRÈS
  `%ToString(string)`… c'est l'ordre juste : écrire l'inverse (ToInteger d'abord) — « sv » devient
  « vs », rouge. (b) Dans `%RegexExecRaw`, écrire `lastIndex = i + 1` AVANT `regex_search` (la faute
  du scanneur qui « avance » `lastIndex`) : le cas interrompu rougit deux fois (lastIndex en vol, puis
  « 1,2 »). (c) Ne pas écrire 0 sur un échec non global : rouge. (d) `%IsConstructCall` qui rend
  toujours faux : `new RegExp(r) === r` devient vrai — rouge. (e) Traiter `BudgetEpuise` comme
  `PasTrouve` : le cas du budget rend `false` au lieu de lever — rouge. (f) Poser `lastIndex`
  configurable (R4a) : le cas §12.9 rougit — ce qui prouve que **le garde du §9.5 est l'attribut**,
  pas une vérification dans le natif.
- [ ] **Step 6 : vérifications.** `grep -rn "push_frame" src/` → `vm.cpp` seul ; `grep -rn
  "appel_interne\|appeler(" src/web/js/natives_regexp.cpp` → rien ; la contrainte grep des écritures
  de champ du plan B sur `natives_regexp.cpp` → rien ; noms neufs (`RegExpProto`, `IntrIsRegExp`,
  `IntrIsConstructCall`, `IntrInstallRegExp`, `IntrRegexCreate`, `IntrRegexExecRaw`,
  `current_call_constructs`, `regex_step_budget`, `set_regex_step_budget_for_tests`,
  `budget_motifs_`, `nat_regexp_*`, `nat_intr_regex_*`) → 0 ; le cas « l'amorce ne lit aucun nom
  global » de 12a **toujours vert** (`regexpDepuis`, `exec` sont des locales de l'IIFE) ; la mention
  d'orpheline de `regex_search` retirée ; `hermeticite.py`, `couches.py --strict`.
- [ ] **Step 7 : commit** — `feat(js): RegExp, exec et test en habillages, lastIndex ecrit apres l'appariement`.

---

### Task R5 : `String.prototype.{match, replace, search, split}` à motif

**Pourquoi** (§11.1 : la raison d'être du second moteur ; §25.1 : le J3 ne se clôt pas sans elles).
Les quatre exécutent du code utilisateur (`new RegExp(x)` fait `ToString`, `replace` rappelle une
fonction) : **habillages**, autour de deux intrinsèques neuves.

**Files :** Modify `src/web/js/builtins_boot.cpp`, `src/web/js/native.hpp`,
`src/web/js/natives_regexp.cpp`, `src/web/js/natives_intrinsics.cpp` (`%ExpandReplacement`),
`src/web/js/natives_string.cpp` (retirer `match`, `search`), `tests/test_web_js_regexp.cpp`.
(`tests/test_web_js_string.cpp` n'est PAS touché : 11e n'y pose aucun cas du refus de
`match`/`search`.)

**Interfaces :**
- Consumes : `exec`, `regexpDepuis` (locales de l'amorce, R4b) ; `%DenseAppend`, `%StringSlice`,
  `%StringIndexOf`, `%SplitString`, `%ExpandReplacement`, `%CheckCoercible`, `%ToUint32`,
  `%IsCallable` (12a, 12b) ; `Function.prototype.apply` (11d).
- Produces (neuves) : `IntrRegexSearch`, `IntrSetLastIndex` ; `%ExpandReplacement` passe de 4 à
  **5** arguments.

| `%nom` | arité | Ce qu'il fait |
|---|---|---|
| `RegexSearch(R, S, q, fin)` | 4 | `regex_search(…, q, fin, …)` : `null`, ou un tableau NEUF `[début, fin, cap1, …, capN]` (captures : chaîne ou `undefined`). **N'écrit pas `lastIndex`, ignore `global`** : c'est SplitMatch (§15.5.4.14) et la recherche de `search` (§15.5.4.12). Budget et pile : la même `Error` nommée qu'`%RegexExecRaw` ; `Interrompu` → `Interrupted`, rien d'écrit. |
| `SetLastIndex(R, v)` | 2 | `[[Put]](R, "lastIndex", v, true)` : non inscriptible → `TypeError`. Pour `match`/`replace` globaux (§15.5.4.10 étape 8.a et 8.f.iii.2). |
| `ExpandReplacement(rep, trouve, pos, s, caps)` | **5** | Tableau 22 de §15.5.4.11 ; `caps` : un tableau dense (ou `undefined` = aucune capture, la forme à chaîne de 12b). `$n` (1-9, non suivi d'un chiffre qui formerait un `$nn` ≤ m) et `$nn` (01-99) : ≤ m → la capture (`undefined` → `""`) ; > m : « implementation-defined » — retenu, celui des navigateurs (ES2015 GetSubstitution) : `$nn` > m mais `n` ≤ m → la capture n suivie du chiffre ; sinon le texte tel quel. `$0`, `$00` : tels quels. |

**L'amorce — donnée EN ENTIER** (remplace les habillages `split` et `replace` de 12b, **sans** les
refus temporaires de R4b) :

```js
  // --- les formes à motif (satellite R5 ; ES5.1 §15.5.4.10-.12, .14) -----------
  // L'apply ORIGINAL, capturé PENDANT l'amorce (avant tout script) sur une fonction
  // de l'amorce elle-même : aucun nom global lu, et un script qui écrase
  // Function.prototype.apply ne change rien ici. %Call(appliquer, f, t, args) = f.apply(t, args).
  var appliquer = estObjet.apply;
  function motifDe(regexp) { return %IsRegExp(regexp) ? regexp : regexpDepuis(regexp, void 0); }
  // §15.5.4.10 étape 8 : lastIndex à 0, puis l'exec STANDARD jusqu'à null ; un
  // appariement VIDE avance lastIndex d'une unité (sinon : boucle sans fin).
  function tousLesResultats(rx, S) {
    %SetLastIndex(rx, 0);
    var tous = [], precedent = 0, r, ici;
    for (;;) {
      r = exec(rx, S, 0);
      if (r === null) return tous;
      ici = rx.lastIndex;
      if (ici === precedent) { %SetLastIndex(rx, ici + 1); precedent = ici + 1; } else precedent = ici;
      %DenseAppend(tous, r);
    }
  }
  %Install('StringProto', 'match', function (regexp) {
    var S = %ToString(%CheckCoercible(this));
    var rx = motifDe(regexp);
    if (!rx.global) return exec(rx, S, 0);
    var tous = tousLesResultats(rx, S), A = [], i;
    if (tous.length === 0) return null;
    for (i = 0; i < tous.length; i++) %DenseAppend(A, tous[i][0]);
    return A;
  }, 1);
  // §15.5.4.12 : lastIndex et global IGNORÉS, lastIndex INCHANGÉ.
  %Install('StringProto', 'search', function (regexp) {
    var S = %ToString(%CheckCoercible(this));
    var r = %RegexSearch(motifDe(regexp), S, 0, S.length);
    return r === null ? -1 : r[0];
  }, 1);
  // §15.5.4.11. ⚠️ TOUS les appariements D'ABORD (« in the same manner as in
  // String.prototype.match »), PUIS les remplacements : une fonction de
  // remplacement qui touche lastIndex ne change PAS la liste (Review Focus n° 7).
  %Install('StringProto', 'replace', function (searchValue, replaceValue) {
    var S = %ToString(%CheckCoercible(this));
    var motif = %IsRegExp(searchValue);
    var cherche = motif ? searchValue : %ToString(searchValue);
    var fonction = %IsCallable(replaceValue);
    var rep = fonction ? replaceValue : %ToString(replaceValue);
    var tous = [], r, pos, k, j, m, position, captures, args, out = '', fin = 0, rempl;
    if (!motif) {
      pos = %StringIndexOf(S, cherche, 0);
      if (pos < 0) return S;
      r = fonction ? %ToString(%Call(rep, void 0, cherche, pos, S)) : %ExpandReplacement(rep, cherche, pos, S, void 0);
      return %StringSlice(S, 0, pos) + r + %StringSlice(S, pos + cherche.length, S.length);
    }
    if (cherche.global) tous = tousLesResultats(cherche, S);
    else { r = exec(cherche, S, 0); if (r !== null) %DenseAppend(tous, r); }
    for (k = 0; k < tous.length; k++) {
      r = tous[k]; m = r[0]; position = r.index; captures = [];
      for (j = 1; j < r.length; j++) %DenseAppend(captures, r[j]);
      if (fonction) {
        args = [m];
        for (j = 0; j < captures.length; j++) %DenseAppend(args, captures[j]);
        %DenseAppend(args, position);
        %DenseAppend(args, S);
        rempl = %ToString(%Call(appliquer, rep, void 0, args));
      } else {
        rempl = %ExpandReplacement(rep, m, position, S, captures);
      }
      out += %StringSlice(S, fin, position) + rempl;
      fin = position + m.length;
    }
    return out + %StringSlice(S, fin, S.length);
  }, 2);
  // §15.5.4.14 : limit (étape 5) AVANT separator (étape 8), et une RegExp n'est PAS convertie.
  %Install('StringProto', 'split', function (separator, limit) {
    var S = %ToString(%CheckCoercible(this));
    var lim = limit === void 0 ? 4294967295 : %ToUint32(limit);
    var motif = %IsRegExp(separator);
    var R = motif ? separator : (separator === void 0 ? void 0 : %ToString(separator));
    if (lim === 0) return [];
    if (separator === void 0) return [S];
    return motif ? separerParMotif(S, R, lim) : %SplitString(S, R, lim);
  }, 2);
  // Étapes 10-16 pour un motif. SplitMatch est [[Match]] ANCRÉ en q -- lastIndex et
  // global ignorés. %RegexSearch(R, S, q, s - 1) rend le premier q' >= q où il
  // réussit : les q intermédiaires sont les « z is failure, q = q + 1 » de la norme,
  // et « q ≠ s » exclut l'essai en s (d'où s - 1).
  function separerParMotif(S, R, lim) {
    var A = [], s = S.length, p = 0, q = 0, z, e, i;
    if (s === 0) return %RegexSearch(R, S, 0, 0) === null ? [S] : A;
    while (q < s) {
      z = %RegexSearch(R, S, q, s - 1);
      if (z === null) break;
      e = z[1];
      if (e === p) { q = z[0] + 1; continue; }         // vide à la fin du morceau précédent
      %DenseAppend(A, %StringSlice(S, p, z[0]));
      if (A.length === lim) return A;
      for (i = 2; i < z.length; i++) {                 // les captures, undefined COMPRIS
        %DenseAppend(A, z[i]);
        if (A.length === lim) return A;
      }
      p = e;
      q = p;
    }
    %DenseAppend(A, %StringSlice(S, p, s));
    return A;
  }
```

  (⚠️ `estObjet.apply` est lu PENDANT l'amorce : vérifier que 11d pose `apply` sur
  `Function.prototype` **avant** `executer_amorce` — sinon `appliquer` vaut `undefined` et le
  premier rappel lève ; le dire, et à défaut écrire une intrinsèque `%Apply(f, t, tableau)` qui
  pousse l'appel par le même chemin que `%Call`.)

**Les retraits, un par un** (décision n° 7) : (1) dans `native.hpp`, les deux lignes de `match` et
`search` posées par 11e (leurs `NativeId`, leurs déclarations), et leurs définitions dans
`natives_string.cpp` — l'énumération et la table se resserrent ensemble (`natifs_bien_ranges`) ;
(2) **sans objet** — 11e ne pose aucun cas de ce refus (un refus temporaire n'a pas de cas) : les
cas réels ci-dessous en tiennent lieu, rien n'est retiré de `tests/test_web_js_string.cpp` ; (3) les deux refus « ⚠️ RETIRÉ PAR LA TÂCHE R5 » de R4b
(les habillages ci-dessus les remplacent) ; (4) l'appel de 12b à `%ExpandReplacement` à quatre
arguments (l'habillage ci-dessus passe `void 0`).

- [ ] **Step 1 : les cas** (ajoutés à `tests/test_web_js_regexp.cpp` ; `kJ` est l'aide de tableau
  de R4a) :

```cpp
TEST(web_js_regexp_match_and_search_follow_15_5_4_10_and_12) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, kJ) == "undefined");
  CHECK_EQ(ev(vm, u"j('abcabc'.match(/b/g)) + ',' + 'abcabc'.match(/b/).index + ',' + 'abc'.match(/x/g) + ',' + 'abc'.match(/x/)"),
           std::string("b|b,1,null,null"));
  CHECK_EQ(ev(vm, u"j('a1b22'.match(/\\d*/g))"), std::string("|1||22|"));              // le +1 sur un vide
  CHECK_EQ(ev(vm, u"'abc'.match('b').index + ',' + 'a.c'.match('.')[0]"), std::string("1,a"));   // new RegExp(x)
  CHECK_EQ(ev(vm, u"var r = /a/g; r.lastIndex = 2; 'aaa'.match(r).length + ',' + r.lastIndex"), std::string("3,0"));
  CHECK_EQ(ev(vm, u"'aaa'.match(/^a/gm).length"), std::string("1"));
  CHECK_EQ(ev(vm, u"'abcb'.search(/b/) + ',' + 'abc'.search(/x/)"), std::string("1,-1"));
  CHECK_EQ(ev(vm, u"var r = /b/g; r.lastIndex = 3; 'abcb'.search(r) + ',' + r.lastIndex"), std::string("1,3"));
  CHECK_EQ(ev_err(vm, u"'a+b'.search('+')").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(ev(vm, u"String.prototype.match.call(null, /a/)"), std::string("THROW"));
}

TEST(web_js_regexp_replace_expands_table_22) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'aaa'.replace(/a/, 'b') + ',' + 'aaa'.replace(/a/g, 'b')"), std::string("baa,bbb"));
  CHECK_EQ(ev(vm, u"'abc'.replace(/(b)/, '[$1$2$01$10$0$$$&$`$\\']')"), std::string("a[b$2bb0$0$bac]c"));
  CHECK_EQ(ev(vm, u"'$1,$2'.replace(/(\\$(\\d))/g, '$$1-$1$2')"), std::string("$1-$11,$1-$22"));   // l'exemple d'ES5.1
  CHECK_EQ(ev(vm, u"'aaaaaaaaaa,aaaaaaaaaaaaaaa'.replace(/^(a+)\\1*,\\1+$/, '$1')"), std::string("aaaaa"));  // le PGCD de §15.10.2.5
  CHECK_EQ(ev(vm, u"'x'.replace(/(?:)/g, '-') + '|' + 'a\\nb'.replace(/^/gm, '>')"), std::string("-x-|>a\n>b"));
  CHECK_EQ(ev(vm, u"'abc'.replace(/(b)/g, '$11') + 'abc'.replace(/b/, '$')"), std::string("ab1ca$c"));
  CHECK_EQ(ev(vm, u"var r = /x/; 'xx'.replace(r, 'y') + r.lastIndex"), std::string("yx0"));
}

TEST(web_js_regexp_replace_calls_back_with_captures_offset_and_string) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'abc'.replace(/(b)(x)?/, function(m, c1, c2, off, s){ return m + '/' + c1 + '/' + c2 + '/' + off + '/' + s })"),
           std::string("ab/b/undefined/1/abcc"));
  CHECK_EQ(ev(vm, u"var log = ''; 'ab'.replace(/(a)|(b)/g, function(){ log += arguments.length + ':'; return '' }); log"),
           std::string("5:5:"));
  CHECK_EQ(ev(vm, u"'abc'.replace(/b/g, function(){ return { toString: function(){ return 'Z' } } })"), std::string("aZc"));
  // L'apply capturé : écraser Function.prototype.apply ne change rien.
  CHECK_EQ(ev(vm, u"Function.prototype.apply = null; 'abc'.replace(/(b)/, function(m, c){ return c + c })"), std::string("abbc"));
}

// REVIEW FOCUS n° 7 : TOUS les appariements, PUIS les rappels. Un moteur qui
// entrelace verrait lastIndex = 7 > 3 après le premier rappel et rendrait "baa".
TEST(web_js_regexp_replace_collects_every_match_before_calling_back) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var r = /a/g; 'aaa'.replace(r, function(){ r.lastIndex = 7; return 'b' }) + ',' + r.lastIndex"),
           std::string("bbb,7"));
  CHECK_EQ(ev(vm, u"var n = 0; 'aaa'.replace(/a/g, function(){ n++; return '' }); n"), std::string("3"));
}

// REVIEW FOCUS n° 8 : les captures ÉPISSÉES (undefined compris), la limite comptée
// sur les captures aussi. Les exemples sont ceux d'ES5.1 §15.5.4.14.
TEST(web_js_regexp_split_splices_captures_and_honours_the_limit) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, kJ) == "undefined");
  CHECK_EQ(ev(vm, u"j('A<B>bold</B>and<CODE>coded</CODE>'.split(/<(\\/)?([^<>]+)>/))"),
           std::string("A|U|B|bold|/|B|and|U|CODE|coded|/|CODE|"));
  CHECK_EQ(ev(vm, u"j('A<B>bold</B>'.split(/<(\\/)?([^<>]+)>/, 4))"), std::string("A|U|B|bold"));
  CHECK_EQ(ev(vm, u"j('ab'.split(/a*?/)) + '#' + j('ab'.split(/a*/)) + '#' + ''.split(/a*/).length + '#' + ''.split(/b/).length"),
           std::string("a|b#|b#0#1"));
  CHECK_EQ(ev(vm, u"j('test'.split(/(?:)/)) + '#' + j('a,b'.split(/(,)/)) + '#' + 'abc'.split(/b/, 0).length"),
           std::string("t|e|s|t#a|,|b#0"));
  CHECK_EQ(ev(vm, u"var r = /,/g; r.lastIndex = 2; 'a,b'.split(r).length + ',' + r.lastIndex"), std::string("2,2"));
  CHECK_EQ(ev(vm, u"var log = ''; 'a,b'.split({ toString: function(){ log += 's'; return ',' } },"
                  u" { valueOf: function(){ log += 'l'; return 2 } }); log"), std::string("ls"));   // 12b, toujours vert
}
```

  (Chaque attendu rejoué contre Node v20.20.0 ; ici, ES5.1 et ES2015 ne diffèrent pas. `kJ`
  s'évalue en `undefined` : c'est une déclaration de fonction.)
- [ ] **Step 2 : rouge** (les refus de 11e et de R4b). **Step 3 : implémenter, puis les trois
  retraits (1), (3), (4)** — le (2) est sans objet. **Step 4 : Release ET Debug** ; les cas de 12b sur `split`/`replace` à chaîne restent
  verts **sans être touchés** (le dire).
- [ ] **Step 5 : discrimination.** (a) Dans `replace`, appeler la fonction DANS la boucle de
  `tousLesResultats` (entrelacer) : « bbb,7 » devient « baa,… » — rouge. (b) Retirer le `+ 1` sur un
  appariement vide de `tousLesResultats` : `'x'.replace(/(?:)/g, '-')` ne termine pas — elle
  **doit** finir par `ABORT` au budget de la machine (`kMaxSteps`) ; le dire, avec la durée.
  (c) Faire `split` avec `exec` (qui lit et écrit `lastIndex`) au lieu de `%RegexSearch` : le dernier
  cas de split rougit (`r.lastIndex` change). (d) Dans `%ExpandReplacement`, traiter `$nn` avant de
  regarder `m` : `$10` avec une seule capture rend `$10` — rouge. (e) Remplacer `%Call(appliquer, …)`
  par `rep.apply(void 0, args)` : le cas `Function.prototype.apply = null` rougit, ET « l'amorce ne
  lit aucun nom global » reste vert (ce n'est pas un nom global — le dire : c'est la raison du cas).
- [ ] **Step 6 : vérifications.** `grep -rn "satellite RegExp" src/ tests/` → plus aucun message de
  refus (seulement des commentaires d'historique, à recenser) ; noms neufs (`IntrRegexSearch`,
  `IntrSetLastIndex`, `nat_intr_regex_search`, `nat_intr_set_last_index`) → 0 ; « l'amorce ne lit
  aucun nom global » vert ; O6 s'il est déjà livré (sinon à 16).
- [ ] **Step 7 : commit** — `feat(js): match, replace, search et split a motif, les refus nommes du satellite retires`.

---

### Task R6a : le fuzz du motif, de la feuille à la machine

**Pourquoi** (§24.6 : « le motif d'expression régulière — **la cible la plus rentable du jalon**,
parce que son analyseur est neuf et son espace d'entrée petit » ; §11.3 : « il trouverait le
troisième SIGSEGV par récursion du dépôt »). Patron de `tests/test_web_html_fuzz.cpp` (itérations
par `TERMOS_FUZZ_ITERS`, défaut 2 000 ; un échec imprime **sa graine**), **sans**
`html_oracles.hpp` (il inclut `web/dom` : interdit à un test js) — un xorshift local, graine écrite
en dur.

**Files :** Create `tests/test_web_js_regex_fuzz.cpp`.

**Le générateur** (conscient de la structure : des octets au hasard n'atteindraient jamais un
`LookEnd` dans une répétition) — des fragments tirés et concaténés : `a`, `b`, `.`, `^`, `$`, `\b`,
`\B`, `\d`, `\W`, `\s`, `\1`, `\2`, `\10`, `\0`, `\x4`, `\u00e9`, `\c`, `\$`, `[`, `[^`, `]`, `-`,
`[a-c]`, `[\b]`, `[b-a]`, `(`, `(?:`, `(?=`, `(?!`, `)`, `|`, `*`, `+`, `?`, `*?`, `{`, `}`, `{2}`,
`{0,3}`, `{2,1}`, `{99999999999}`, `é`, `ß`, `\u0130`, un caractère ASCII tiré ; un motif de 1 à
40 fragments, et une fois sur cinquante une **répétition** d'un fragment (300 à 70 000 fois : les
deux bornes d'entrée). Drapeaux tirés dans `{"", "g", "i", "m", "gim", "x", "gg"}`. Sujets : 0 à 64
unités tirées dans `{a, b, A, é, É, ß, ſ, \u212A, \n, " "}`.

**Les oracles** (un échec = `th::fail` avec la graine, le motif échappé et le sujet) :
1. **Ne pas planter, ne pas boucler** : `regex_compile` rend `Ok`, `Syntaxe` (message **non vide**)
   ou `Interrompue` ; `regex_search` (budget 200 000, `Interrupt` qui s'arrête après 4 096
   consultations) rend l'une des cinq issues.
2. **L'ancrage est cohérent avec la recherche** (oracle neuf, bon marché) : si `regex_search(p, s,
   0, n)` trouve en `k`, alors `regex_search(p, s, k, k)` rend **les mêmes captures**, et pour tout
   `j < k`, `regex_search(p, s, j, j)` rend `PasTrouve` (sauf `BudgetEpuise`/`PilePleine`, qui
   suspendent l'oracle pour ce tirage — les compter).
3. **Une fois sur dix, de bout en bout** par une `Vm` (budget de motifs réduit,
   `set_max_steps_for_tests(200'000)`) : `try { new RegExp(P, F).exec(S) } catch (e) { e.name }` —
   l'issue est `Normal` ou `Throw`, et un `Throw` porte `SyntaxError`, `TypeError` ou `Error`
   (jamais un `Abort` sans cause).
4. **Imprimer** : tirages, compilés / refusés / interrompus, et par issue d'appariement — un fuzz dont
   99 % des motifs sont refusés ne fuzze pas la machine (le dire si c'est le cas, et rééquilibrer
   les fragments).

- [ ] **Step 1 : le cas** `web_js_regex_fuzz_holds_on_every_drawn_pattern`. **Step 2** : il doit
  passer d'emblée — le **rouge** est fabriqué en (Step 4).
- [ ] **Step 3 : Release ET Debug, puis `TERMOS_FUZZ_ITERS=200000` une fois en Debug** : rapporter
  la durée et les comptes. Un défaut trouvé est corrigé **dans la tâche qui possède le code** (R1,
  R2, R3, R4b, R5), avec son cas propre dans le fichier de cette tâche — jamais seulement « le fuzz
  passe maintenant ».
- [ ] **Step 4 : discrimination.** (a) Retirer la borne de profondeur (R1) : le fuzz **doit**
  planter sous ASan (fragment répété `(`) — et la graine imprimée doit le rejouer seule. (b) Faire
  écrire `regex_search` dans `captures` sur `PasTrouve` : l'oracle 2 rougit-il ? Le dire.
  (c) Injecter un `abort()` dans la branche `kCourseLente` : la graine le rejoue. Retirer les trois.
- [ ] **Step 5 : vérifications.** O6 (si 16 est déjà livrée ; sinon à 16) : vérifier que
  `test_web_js_regex_fuzz.cpp` figure dans la liste FERMÉE des exclusions d'O6, par nom exact
  (l'y ajouter s'il n'y est pas : décision n° 8 b), et
  que les six intrinsèques et le natif RegExp sont **atteints** — un zéro nommé est un cas manquant
  dans le fichier de sa tâche ; `couches.py --strict` (le fuzz n'inclut que `harness.hpp`,
  `js_eval.hpp` et `web/js/js.hpp`).
- [ ] **Step 6 : commit** — `test(js): le fuzz du motif, de l'analyseur a la machine`.

---

### Task R6b : test262 §15.10, le banc des deux bornes de retour arrière, la clôture du satellite

**Pourquoi** (§24.5 : `RegExp` « ECMA-262 §15.10 entier » est une zone du sous-ensemble vendu ;
§11.4 et §16.2 : `kMaxBacktrackSteps` se relève avant d'être crue ; §25.1 : le J3 ne se clôt pas
sans le satellite).

**Files :** Modify `tools/vecteurs.py` (`--test262` : les zones RegExp), `tests/vectors/test262/`
(`REGLE.txt`, `ATTENTES.txt`, `PROVENANCE.txt`, les fichiers), `tests/test_web_js_bench.cpp`,
`src/web/js/bornes.hpp` (les valeurs, si la règle l'exige), la spec, la reprise.

- [ ] **Step 1 : la règle, étendue — écrite AVANT de lancer l'outil** (`REGLE.txt`, même forme que
  17a) : zones `test/built-ins/RegExp/`, `test/language/literals/regexp/`,
  `test/built-ins/String/prototype/match/`, `…/replace/`, `…/search/`, `…/split/` ; **les mêmes
  exclusions par métadonnées** que 17a (`features:` non vide écarte `u`, `y`, `s`, les groupes nommés,
  `Symbol.match`… ; `flags` ; `includes`) ; **plus** : les zones `test/annexB/built-ins/RegExp/` et
  `test/annexB/language/literals/regexp/` (décision n° 9 : ce sont nos extensions), mêmes exclusions. Le plafond de 17a vaut pour le TOTAL : si la zone dépasse sa part, un
  échantillon **déterministe** (un fichier sur k par ordre de chemin, k écrit dans la règle) —
  jamais un choix à la main. Rapporter le compte par zone, et `du -sh tests/vectors` avant/après.
- [ ] **Step 2 : la vente** (`python3 tools/vecteurs.py --test262 /var/tmp/test262/test262-<commit>
  tests/vectors/test262`, le même commit amont que 17a — `PROVENANCE.txt`).
- [ ] **Step 3 : les attentes, une par une.** Un échec est d'abord **un défaut du moteur** : corrigé
  dans la tâche qui possède le code, avec son cas propre. Ne vont à `ATTENTES.txt` que trois raisons
  (décision n° 12) : un écart déclaré (§20.1), un défaut NOMMÉ à corriger, ou **« ES5.1 §N dit X ;
  le fichier vérifie l'édition Y »** — cité mot pour mot depuis le texte d'ES5.1. Attendues de cette
  dernière sorte (à confirmer fichier par fichier, jamais en bloc) : `RegExp.prototype` RegExp
  (§15.10.6), `lastIndex` écrit sur un échec non global (§15.10.6.2 étape 9.a), `new RegExp(re,
  flags)` qui lève (§15.10.4.1), `source`/`global`… propres et non des accesseurs (§15.10.7), un
  `lastIndex` négatif (étape 9.a). Rapporter : passés, échoués attendus (par raison), sautés.
- [ ] **Step 4 : le banc** (`test_web_js_bench.cpp`, il imprime, il n'échoue pas — §24.7) :
  `web_js_bench_regex_backtracking_budget`. **La règle, écrite AVANT de regarder** : « le budget est
  gardé si le MIN Release de dix passes jusqu'à `BudgetEpuise` sur `/(a+)+b/` (30 `a`) tient sous
  **1 seconde** ; sinon il est divisé par la plus petite puissance de dix qui l'y ramène — et le cas
  `.*` sur 8 Mi unités (R2) doit rester `Trouve` sous le budget retenu ». Mesurer aussi `/(a|a)*b/`
  et `/(.*,)*x/` (le corpus du §11.4), et le nombre de pas par seconde (min/max) ; pour
  `kMaxBacktrackDepth`, la mémoire de pointe de `(a|b)*` jusqu'à `PilePleine`
  (`RegexStats::pile_max × 16 octets`). Dix passes, min ET max séparés, `/proc/loadavg` consigné
  (§16.2). Si une valeur change, la changer dans `bornes.hpp` **avec** le chiffre qui la justifie en
  commentaire.
- [ ] **Step 5 : la suite ENTIÈRE**, Release puis Debug (ASan/UBSan) : le nombre de cas avant/après
  le satellite, 0 échec, 0 rapport. La campagne de torture : chaque `*_survive_the_gc_torture` du
  satellite, sous ASan, avec son nombre de collectes.
- [ ] **Step 6 : les commandes du §25.3 qui s'appliquent**, sorties recopiées : n° 1 (`couches.py
  --essai` et `--strict`), n° 2 (`hermeticite.py --essai` et sans argument : **deux** modules
  mesurés (`web/js`, `web/js/regex`) ; `web/bind` est déclaré dans `AUTORISE`, sans `.cpp` avant la
  phase C — le dire), n° 3 **sur `src/web/js/*.o` ET `src/web/js/regex/*.o`**
  (`_GLOBAL__sub_I_` → vide), n° 5 (`push_frame` → `vm.cpp` seul), n° 7 avec les noms neufs du
  satellite. **Les orphelines** (`tools/atteignabilite.py`, comparées par ENSEMBLES à l'état d'avant
  R1) : fermée par le satellite — `canonicaliser` ; aucune neuve.
- [ ] **Step 7 : les retouches de spec — PAS ICI : 17b les fait toutes** (décision du contrôleur ;
  sa liste, plan B tâche 17b étape 5, porte celles du satellite). R6b les vérifie dans le rapport :
  §4.6 (les fichiers de
  `web/js/regex/`, et `bornes.hpp`, `regexp.hpp/.cpp`, `natives_regexp.cpp`) ; §11.2 (la grammaire
  étendue par l'annexe B, décision du contrôleur ; DecimalEscape entier, pas `\1`…`\9`) ; §11.3
  (le jeu d'instructions retenu, et pourquoi quatre instructions de répétition partagent un
  descripteur ; la course) ; §11.4 (la valeur relevée de `kMaxBacktrackSteps`) ; §12.1 (`exec` et
  `test` en habillages, décision n° 11) ; §16.1 (`kMaxBacktrackDepth` : une constante NON MESURÉE de
  plus — refaire le compte constante par constante, après celles de la phase B) ; §20.1 n° 2
  (`kMaxBacktrackDepth` et `kMaxPatternBytes` dans la liste) ; §20 (l'annexe B, extension
  DÉLIBÉRÉE licite par ES5.1 §16) ; §24.5 (la troisième raison d'attente).
- [ ] **Step 8 : la reprise.** Dans `docs/superpowers/notes/2026-09-03-j3-reprise.md` §1, une
  section « Le satellite RegExp est livré » : ce qui est vrai (les formes à motif, la grammaire
  étendue par l'annexe B), les chiffres **mesurés** (suite, banc, test262), ce que 17b reprend
  (ses retouches de spec).
- [ ] **Step 9 : commit** — `test(js): test262 15.10, le banc du budget de retour arriere, la cloture du satellite RegExp`.

---

## Ce que ce plan ne contient pas

- **Le reste de l'annexe B** (`RegExp.prototype.compile`, `RegExp.$1`…, `\k` des groupes nommés) :
  seules les extensions de GRAMMAIRE de B.1.4 sont retenues (décision n° 9).
- **Les drapeaux `u`, `y`, `s`, les groupes nommés, les rétro-anticipations `(?<=…)`** : postérieurs
  à ES5.1, refusés NOMMÉMENT par la grammaire (une `SyntaxError` qui dit le drapeau ou la forme).
- **Un automate sans retour arrière** (Thompson, ou le repli d'un moteur de production) : le §11.4
  tranche pour un budget nommé ; ce plan ne le rouvre pas.
- **Le pont** (phase C) : une RegExp traverse `web/bind` comme tout objet, sans rien de propre.
