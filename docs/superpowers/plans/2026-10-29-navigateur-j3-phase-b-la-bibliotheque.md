# Navigateur — jalon 3, phase B « la bibliothèque » — plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal :** à la fin de cette phase, `js::Vm` porte la bibliothèque standard d'ES5.1 — `Object`,
`Function` (`call`, `apply`, `bind`, `new Function`), `Array`, `String`, `Number`, `Boolean`,
`Math`, `JSON`, `Date`, les erreurs, les globales, `console` — moitié en natifs C++ appelés **par le
répartiteur**, moitié en JavaScript compilé depuis une **amorce** ; le refus nommé d'une intégrée
postérieure à ES5.1 ; O6 ; le fuzz de la source ; et un sous-ensemble vendu de test262 — toujours
**sans arbre, sans réseau, sans processus**.

**Architecture :** un natif est une `Fun` de forme `Native` qui pointe une ligne d'une table
`inline constexpr` (`kNatives[]`, §9.5). Le **répartiteur** (`Vm::appeler`) convertit son receveur
et ses arguments **avant** d'entrer dans le natif, avec le mécanisme de trame du §9.4 : un natif ne
voit que des valeurs déjà converties et **ne peut pas** appeler de JavaScript. Ce qui doit en
appeler (rappels, descripteurs, `toString` des éléments) est écrit **en JavaScript** dans
`builtins_boot.cpp`, compilé en mode `Bootstrap` qui seul ouvre la syntaxe `%nom(…)`. `eval`,
`Function`, `call` et `apply` ne sont ni l'un ni l'autre : le répartiteur les reconnaît (§12.1).

**Tech Stack :** C++20, zéro dépendance, glibc/Linux. Cadre de test maison (`TEST`, `CHECK`,
`CHECK_EQ`, `REQUIRE`) de `tests/harness.hpp`. CMake globe `src/**/*.cpp` : aucun fichier neuf
n'exige de toucher `CMakeLists.txt`.

**Spec :** `docs/superpowers/specs/2026-09-05-jalon-3-javascript-design.md` — **l'autorité** sur le
*quoi*. **Revue de la spec** : `docs/superpowers/notes/2026-09-06-revue-spec-j3.md` — ses
corrections D.2 qui touchent les tâches 10 à 17 sont portées où elles mordent, marquées
« (D.2 mN) ». **Le code livré** par la phase A (`src/web/js/*.hpp`, HEAD `b511ae8` de
`navigateur-j3-phase-a`) est l'autorité sur les **signatures** : ce plan est écrit contre lui, et
là où la spec déclare autre chose (`new_function(Chunk*, uint32_t, Obj*)` au §10 contre le livré
`new_function(Obj*, Chunk*, uint32_t, Env*, Value)`), le livré gagne.

**Socle :** branche **`navigateur-j3-phase-b`, partie de `navigateur-j3-phase-a`** (PAS de `main` :
la phase A n'est pas fusionnée, et la fusionner avant la phase C fait perdre les `<script>` sans
rangée — §1 de `docs/superpowers/notes/2026-09-03-j3-reprise.md`). **2 028 cas** en Release
(compté : `grep -h '^TEST(' tests/*.cpp | wc -l` → 2028 au 29 octobre 2026), **2 027** sous ASan.

---

## Décisions du contrôleur contestées ou affinées — à lire AVANT les tâches

Le brief du contrôleur (`.superpowers/sdd/phase-b-plan-brief.md`, rulings R1 à R13) a été lu contre
la spec et le code livré. Voici ce qui n'a pas été suivi tel quel, avec la preuve et la correction
retenue par ce plan. Le reste est porté tel quel, chaque ruling à sa tâche.

1. **R3, repli « les tests partagent un Chunk d'amorce par une statique LOCALE dans tests/ » —
   CONTESTÉ, impossible.** Un `Chunk` est une **cellule d'UN tas** : `heap.hpp:64`
   (`~Heap(); // détruit TOUT, type exact`) le détruit avec son `Heap`, et ses constantes sont des
   `Str*` **de ce tas** (`chunk.hpp:34`, `std::vector<Value> constantes; // … TRACÉES`). Chaque cas
   construit son propre `Heap` : un Chunk partagé pendrait dès le premier `~Heap`. **Correction** :
   la tâche 12a MESURE le coût (protocole §16.2) ; s'il dépasse 2 ms en Release, l'étape
   conditionnelle 12a-8 introduit une **image d'amorce indépendante du tas**
   (`BootstrapImage` : code, constantes en `std::u16string`/`double`, gabarits à noms en clair),
   produite une fois par processus dans une **statique locale de fonction de `src/`** (aucun
   constructeur global) et scellée dans chaque tas par `seal_bootstrap(Heap&, const
   BootstrapImage&)`. Elle sert aussi la phase C (une amorce par fenêtre).
2. **R2, la découpe — AFFINÉE.** (a) 11a est scindée : **11a** « la cellule `Box` et les
   primitives », **11b** « le répartiteur des natifs » ; les 11b à 11e du brief deviennent **11c à
   11f**. (b) `Object.getOwnPropertyDescriptor` passe de 11c à **12b** : ES5.1 §15.2.3.3 contrôle
   le TYPE de `O` (étape 1) **avant** `ToString(P)` (étape 2), et le répartiteur convertit les
   arguments avant d'entrer dans le natif — l'ordre exact exige un habillage JS. (c)
   `String.prototype.split` passe de 11e à **12b** pour la même raison : ES5.1 §15.5.4.14 convertit
   `limit` (étape 5) **avant** `separator` (étape 8). (d) L'ordre de for-in (indices croissants
   d'abord) passe de 12b à **11c**, avec `Object.keys` : UN SEUL ordre, une seule fonction. (e) La
   fin de phase (R13) est une tâche à part, **17b** ; test262 est **17a**. (f) Le 12a du brief
   (l'amorce ET les descripteurs) est scindé : **12a** le mécanisme (`%nom`, le Chunk d'amorce, les
   deux constructeurs, le refus nommé, les erreurs en JS, qui le prouvent), **12b** les descripteurs
   (`defineProperty(ies)`, `create`, `getOwnPropertyDescriptor`, `toLocaleString`) et les habillages
   (`split`, `replace`, l'aide d'`apply`) ; `Array` (le 12b du brief) devient **12c**. (g)
   L'amorce exige une chose que le brief ne dit pas : ses fonctions reçoivent le `this` BRUT et n'ont
   ni `prototype` ni [[Construct]] (ES5.1 §15 : une intégrée n'est pas du « code de fonction » au
   sens du §10.4.3) — sinon `String.prototype.split.call(null)` verrait l'objet global au lieu de
   lever (`push_frame`, vm.cpp:709-710, remplace un `this` nul par le global) : le drapeau
   `kFunBuiltin`, posé par le compilateur en mode `Bootstrap`.
3. **R4, le nom `Clock` — CONTESTÉ.** `grep -rnw Clock src/ | grep -v '^src/web/js/'` rend 25
   lignes (`src/daemon/daemon.cpp:167`, `FrameClock::Clock::time_point`) : la contrainte « tout nom
   public neuf à zéro occurrence hors de `src/web/js/` » (Global Constraints) le refuse. Retenu :
   **`js::ScriptClock`** et **`js::RealScriptClock`** (0 occurrence, vérifié). `RandomSource` et
   `KernelRandom` : 0, gardés. La structure d'environnement du constructeur s'appelle
   **`VmCoutures`**.
4. **R5 — AFFINÉE, la règle mécanique mord plus loin que le brief.** Le chemin rapide dense doit
   aussi exiger qu'AUCUN objet de la chaîne de prototypes ne porte de clé d'indice : ES5.1
   §8.12.5 ([[Put]]) consulte [[GetProperty]] **sur toute la chaîne** — un mutateur posé par
   `Object.defineProperty(Array.prototype, "3", {set: f})` doit être appelé par `[0,1,2].push(9)`.
   Le chemin rapide d'ajout de `SetElem` livré (`vm.cpp:1446-1451`) l'ignore aujourd'hui (écart
   parqué m9 de la tâche 7) : il gagne le même garde (`Obj::has_index_keys()`, neuve). Et
   **`Array.prototype` doit être un `Arr`** (ES5.1 §15.4.4 : « itself an array », `[[Class]]`
   "Array") — `vm.cpp:244` le crée par `new_object` : corrigé en 11a.
5. **R6 — AFFINÉE.** Les compteurs d'époque sont des **membres STATIQUES de `Heap`** (Debug
   seulement, constants à l'initialisation : aucun constructeur global), parce que plusieurs
   mutateurs d'`Obj` ne reçoivent pas de `Heap&` (`Obj::remove_own`, `object.hpp:61` ;
   `Obj::prevent_extensions`, `object.hpp:38` ; `Args::unmap`, `object.hpp:207`) et doivent compter.
   Le champ de `NativeEntry` s'appelle `rejouable`.
6. **R9 — AFFINÉE.** `native.hpp` n'inclut que `value.hpp` et `web/engine/interrupt.hpp` et
   **déclare d'avance** `Vm`, `Completion` et `ErrorKind` (un type de retour incomplet est légal dans
   une déclaration de fonction ; essai compilé dans `/var/tmp/planb/t.cpp` sous `-Wall -Wextra
   -Wpedantic -Werror`, `nm` : aucun `_GLOBAL__sub_I_`) ; c'est `vm.hpp` qui inclut `native.hpp`,
   jamais l'inverse. Et un **second** champ, `Verif receveur_verifie`, distinct de `Coerce` (le
   vocabulaire partagé avec `Foreign::arg_spec` reste à quatre valeurs) : ES5.1 §15.7.4.7
   (`toPrecision`) et §15.7.4.6 (`toExponential`) **contrôlent `this` à l'étape 1, avant** de
   convertir l'argument ; le répartiteur fait ce contrôle **avant** les conversions.
7. **R2 « coercition du receveur et des arguments PAR LE RÉPARTITEUR » — AFFINÉE, deux pièges.**
   (a) L'opérande de `Call` est un `u8` **figé dans le bytecode** (`opcode.hpp`,
   `{"Call", Operande::U8}`) : une instruction qui a réécrit sa pile (dépliage d'`apply`, d'un
   `bind`) ne peut PLUS se rejouer — d'où le **tremplin** (11d ; 11b pose un refus nommé
   temporaire) : quand un appel déplié doit exécuter du JS pour convertir, il s'engage dans une
   trame à lui, qui possède sa pile. Et un APPEL INTERNE vers un natif (accesseur, `valueOf`) ne
   convertit jamais en place : ses arguments sont des cases de l'APPELANT (la valeur qu'un
   `o.x = v` laisse comme résultat) — ils sont recopiés au-dessus de `sp_`. (b) Un
   natif reçoit le `this` **brut** : `push_frame` remplace un `this` nul par le global
   (`vm.cpp:709-710`, ES5.1 §10.4.3, code de FONCTION) ; une intégrée ne le fait pas
   (`String.prototype.indexOf.call(null)` lève).
8. **R8 — AFFINÉE.** Le message doit NOMMER la méthode appelée, et `Call` ne porte que `argc`
   (`opcode.hpp`, `{"Call", Operande::U8}`). Retenu : une **table latérale** du `Chunk`
   (`noms_appeles`, neuve), remplie par le compilateur pour un appel dont l'appelé est `o.nom`, lue
   **seulement** par la rédaction du message — comme la table des noms connus.
9. **R11 « un cas unique qui rejoue TOUT le corpus sur une Vm partagée » — CONTESTÉ sur « une Vm
   partagée ».** Le corpus contient des scripts qui empoisonnent l'état global (tests de
   redéfinition : `var eval = …`, `Array.prototype.x = …`, globales écrasées) : rejoués à la suite
   sur une seule Vm, ils feraient échouer les suivants et masqueraient des natifs ATTEINTS. Retenu :
   **une Vm neuve par script, compteurs SOMMÉS** dans le cas — la même couverture, sans couplage
   d'ordre. Le gain n'est pas mesuré (« non mesuré »), c'est un raisonnement ; la spec (§23.4) dit
   « une Vm partagée » : écart à reporter à la spec à la fin de phase.
10. **R2 11a « attributs porteurs du §12.9 » — AFFINÉE.** Aucune fonction n'a de `length` en
    phase A : `Vm::creer_fonction` (`vm.cpp:1030-1049`) ne pose que `prototype`. La ligne
    « `length` d'une fonction » du §12.9 exige donc une **propriété neuve** sur CHAQUE fonction
    (script, native, liée, intrinsèque), posée en 11a pour les fonctions de script.
11. **R2 10b — AFFINÉE.** ES5.1 §15.5.4.16 : « les unités de code 16 bits sont traitées comme des
    points de code du plan de base ; les substituts sont transférés tels quels ». La table est donc
    **BMP seulement** ; `"𐐨".toUpperCase()` rend `"𐐨"` (ES5.1 littéral), et ce n'est pas un écart.
12. **R3 « INSTANCIE les fonctions de l'amorce » — précisé.** Instancier, c'est **exécuter** le
    programme d'amorce une fois par `Vm` (il crée ses fermetures et les pose par `%Install`) : la
    machine tourne dans le constructeur, sous une `Interrupt` locale sans source.

Confirmés tels quels, avec la vérification : **R7** (`grep -rn set_prototype src tests` → la seule
définition, `object.hpp:36` ; aucun appelant) ; **R12** (`ls tests/ | grep -i 'js.*fuzz'` → rien) ;
**R1**, **R10**, **R13**.

---

## Pourquoi un plan par phase, et ce qu'il ne contient pas

Ce plan couvre les tâches **10 à 17** du §25.2 de la spec, découpées en lettres (R1). Il ne
contient **pas** :
- **le satellite `RegExp`** (`web/js/regex`, tâches R1 à R6b de
  `docs/superpowers/plans/2026-10-29-navigateur-j3-satellite-regexp.md`) : son propre plan, exécuté
  SUR CETTE BRANCHE, ENTRE ces tâches (ordre ci-dessous). Ce que chaque forme à motif fait, tâche par
  tâche — jamais un résultat faux (§11.1, §25.1) : le littéral `/…/` est refusé à la compilation
  (`compiler.cpp:450`, phase A) jusqu'à **R4a** ; `match` et `search` sont des refus nommés posés
  par **11e** (« ⚠️ RETIRÉ PAR R5 (satellite) »), retirés par **R5** ; `split` et `replace` (12b)
  n'ont pas de forme à motif tant qu'aucune RegExp n'existe, puis **R4b** y pose des refus nommés
  TEMPORAIRES que **R5** retire ; `new RegExp` n'existe pas (le `ReferenceError` générique) jusqu'à
  **R4b**, qui livre le vrai constructeur. Ce plan livre `case_table.hpp` et `canonicaliser()`, que
  le satellite consomme (tâche R3) ;
- **le pont** (`web/bind`, tâches 18 à 22 : phase C) — `PageBindings` réexportera les constantes
  de `js::LogRing` et injectera `ScriptClock`/`RandomSource` par `VmCoutures` ;
- **les défauts du J2** (tâches 23 à 29 : phase D).

**Convention de ce plan.** Les **en-têtes NEUFS** sont donnés **en entier** (ce sont les contrats).
Pour un en-tête **modifié**, le plan donne en entier **chaque déclaration ajoutée ou changée, dans
son bloc**, et dit où elle s'insère ; le reste du fichier est inchangé. Les **cas de test** sont
donnés en entier. Le **code d'implémentation** est donné en entier là où il porte un piège ;
ailleurs, l'algorithme ES5.1 (avec son numéro), la règle qui mord et le cas qui la prouve.

⚠️ **Le code de ce plan peut porter des bogues** — leçon n° 1 du J2. Le dire au rapport **avec la
commande qui le prouve**, jamais s'y conformer en silence. ⚠️ **Toute signature marquée « neuve »
a été inventée par ce plan** : si elle ne compile pas contre le code, c'est le plan qui a tort.

---

## Global Constraints

Celles de la phase A valent toujours :
- **Le namespace C++ est `sshos`** (`sshos::web::js`). Délibéré. Ne jamais « corriger ».
- **Zéro dépendance externe.** C++20, glibc/Linux.
- **Ne jamais modifier `CMakeLists.txt`.** Tests **à plat** dans `tests/test_*.cpp` — le glob n'est
  **pas** récursif. Un en-tête d'aide de test (`tests/js_eval.hpp`, `tests/tz_guard.hpp`) n'est
  pas globé : c'est voulu.
- **`RLIMIT_NPROC = 0`** dans le moteur : aucun fil.
- **Aucun constructeur global** dans `src/web/` : tables en `inline constexpr`, **tableaux C à
  taille déduite de l'initialisateur** (§6.3) ; défauts injectables en **statiques locales de
  fonction**. Vérifié sur les OBJETS : commande n° 3 du §25.3.
- **`web/js` n'inclut RIEN de `web/` sauf `web/engine/interrupt.hpp`**, et
  `tests/test_web_js*.cpp` n'incluent de `web/` que `web/js/js.hpp` et `web/engine/interrupt.hpp`
  (`couches.py`, `_test_js_interdit`).
- **Noms interdits** dans `web/js` (§4.5) : `Parser`, `run()`, `layout()`, `next()`, `kind()`,
  `type()`, `cell()`, `data()`, `at()`, `collect()`, `valid()`, `get()`, `set()`. **Tout nom public
  neuf** est vérifié à zéro occurrence hors de `src/web/js/` **à la tâche qui l'introduit** :
  `grep -rnw NOM src/ | grep -v '^src/web/js/' | wc -l   # -> 0`.
- **Aucune récursion C++ dans la machine.** L'analyseur est borné par `kMaxNestingDepth = 256` ;
  le marqueur a une pile explicite ; **le dépliage d'appels (`call`, `apply`, `bind`) est une
  BOUCLE bornée**, jamais une récursion.
- **`[[nodiscard]]`** sur toute fonction dont ignorer le retour est un défaut.
- **Commentaires en français accentué ; commits en français sans accents** ; `\033`, jamais `\e`.
  Fin de message : `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- **Orpheline déclarée** : toute méthode sans appelant de production porte `⚠️ ORPHELINE
  DÉCLARÉE` nommant son futur appelant. Une orpheline de la phase A qui reçoit ici son appelant
  perd sa mention **dans la même tâche** (`parse_function_parts`, `prevent_extensions`).
- **Règle de discrimination** : chaque garde a un cas qui **échoue sans elle**, vérifié en
  **retirant réellement la garde**. **Commiter AVANT toute mutation** (ruling de la tâche 3 de la
  phase A : un `git checkout` de restauration a effacé du travail non commité). Restaurer par
  `git checkout -- FICHIER` **puis `touch FICHIER`** — jamais `cp -p`.
- **Opérations** : jamais de commande détachée (`&`, `nohup`) ; `/var/tmp`, jamais `/tmp` (tmpfs de
  2,7 Go) ; regarder `/proc/loadavg` avant de conclure à un échec de délai.
- **Construction et suite** : `cmake --build build-release -j12 --target termos_tests &&
  build-release/termos_tests`, puis la même chose dans `build-debug` (ASan/UBSan) **avant chaque
  commit de tâche**. Un seul cas : `build-release/termos_tests NOM_DU_CAS`.

Neuves en phase B :
- **Aucun natif n'appelle de JavaScript** (§9.5). Un natif ne reçoit que des valeurs converties
  par le répartiteur ; il ne lit **jamais** une propriété qui peut être un accesseur, sauf une
  propriété **non configurable de données** (§12.9). `grep -rn "push_frame" src/` → `vm.cpp`
  **seul** (commande n° 5 du §25.3), et `grep -rn "appel_interne\|appeler(" src/web/js/natives_*.cpp`
  → **rien**.
- **`Interrupt&` est dans la signature de TOUS les natifs** (§12.1) ; un natif qui boucle sur une
  donnée (`indexOf`, `split`, casse, `trim`, `encodeURIComponent`, `JSON.parse`, la citation de
  `JSON.stringify`, gel d'un tableau — la liste corrigée de D.2 m24 : `join` est en JS,
  `repeat` n'est pas ES5.1) appelle `in.poll()` au moins toutes les 1 024 unités et rend
  `Completion::Kind::Interrupted` sur `in.stopped()` — **seulement AVANT son premier effet
  visible**. Une instruction interrompue se REJOUE en entier (§9.2).
- **ALLOUER D'ABORD, ÉCRIRE ENSUITE** (R6) : un natif n'écrit dans un objet **préexistant** qu'après
  que toutes ses allocations ont réussi. Il écrit par les **mutateurs** d'`Obj` (qui comptent
  l'époque Debug), jamais par un champ : `grep -nE '(->|\.)value *=|(->|\.)flags *=|dense\(\)\[[^]]*\] *='
  src/web/js/natives_*.cpp` → **rien**. Un natif qui ne peut pas tenir la règle le déclare
  (`NativeEntry::rejouable = false`) et son refus devient un `tas_epuise()` direct, ajouté à la
  liste nommée du §9.2.
- **L'ordre des conversions est celui du répartiteur** : vérification de type du receveur
  (`Verif`), puis conversion du receveur, puis des arguments **dans l'ordre**. Pour chaque intégrée,
  **lire l'algorithme ES5.1** : si la norme convertit dans un autre ordre, ou contrôle le type
  d'un ARGUMENT avant d'en convertir un autre, l'intégrée est un **habillage JavaScript** autour
  d'un intrinsèque `%nom` — jamais un natif qui convertit dans le désordre.
- **Un cas ne fige JAMAIS l'absence d'une intégrée qu'une tâche ultérieure de la phase livre**
  (`typeof Boolean` en 11b, quand 11f le pose) : il rougirait à cette tâche, pour une raison qui
  n'est pas un défaut. Un refus TEMPORAIRE (« ⚠️ RETIRÉ PAR LA TÂCHE … ») n'a pas de cas : la tâche
  qui le retire porte le cas du comportement réel.
- **Le refus nommé (§5.2, §12.2) : AUCUNE souche.** La table `kNomsConnus` n'est lue **que** par la
  rédaction d'un message. `grep -rn "kNomsConnus" src/` → `noms_connus.hpp` (définition) et UN
  site de `vm.cpp` : l'aide `nom_connu(…)` (12a), seule à lire la table, appelée par les DEUX
  rédactions (le TypeError d'`op_appel`, le ReferenceError d'`op_nom`).
- **L'amorce ne lit AUCUN nom global** : seulement ses paramètres, ses locales et `%nom(…)` (cas
  `web_js_the_bootstrap_reads_no_global_name`). Un script peut écraser `Object`, `Math` ou
  `Function.prototype.call` : l'amorce ne doit pas en dépendre.

## Review Focus

Cinq entrées que la spec implique, qu'aucun cas nominal n'exerce, et qui mordraient le premier
utilisateur — chacune a son cas dans la tâche qui possède le code :

1. **`String.prototype.indexOf.call({toString: f}, {toString: g})`** — le receveur est converti
   **par le répartiteur**, AVANT l'argument, sans une trame C++ de plus ; `f` puis `g`, une fois
   chacun, et un `call` qui a déplié sa pile **ne se rejoue pas** (§9.4). → tâche **11e**
   (`web_js_string_the_dispatcher_converts_this_then_the_argument_once_each`), mécanisme en 11b et
   11d.
2. **`Array.prototype.push` sur un tableau gelé, et sur un tableau dont un indice est un
   accesseur** — `TypeError` sans rien écrire, et le mutateur appelé avec la bonne valeur ; le
   chemin rapide ne doit PAS les prendre. → tâche **12c**
   (`web_js_array_push_on_a_frozen_or_accessor_array_takes_the_generic_path`).
3. **`JSON.parse` de 100 000 `[`, et `JSON.stringify` d'un cycle** — une `SyntaxError` nommée (et
   jamais un SIGSEGV, y compris sous ASan Debug), et une `TypeError` (jamais une boucle). → tâche
   **13**.
4. **Un `Object.defineProperty` dont le descripteur a un `get` qui LÈVE** — l'exception remonte et
   l'objet cible est **intact** (aucune propriété posée) : le descripteur est lu EN ENTIER, en JS,
   avant le seul appel à `%DefineOwn`. → tâche **12b**
   (`web_js_define_property_reads_the_whole_descriptor_before_writing`).
5. **Un natif interrompu en boucle** — `indexOf` sur 8 Mi unités avec un `Stop` qui tombe DANS le
   natif : il rend la main (`Interrupted`), la reprise rend le bon résultat, et rien n'est rejoué
   à tort. → tâche **11e** (`web_js_string_index_of_on_8_mi_units_yields_to_a_stop`).

---

## Carte des fichiers de la phase B

```
src/web/js/number.hpp/.cpp      nombre_en_texte, texte_en_nombre (extraits de vm.cpp), base, toFixed…  10a, 11f
tools/vecteurs.py               (modifié) --casse                                                     10b
src/web/js/case_table.hpp       GÉNÉRÉ : plages + deltas, expansions inconditionnelles (BMP)          10b
src/web/js/casse.hpp/.cpp       vers_majuscules, vers_minuscules, canonicaliser                      10b
src/web/js/value.hpp            (modifié) CellKind::Box ; Cell::serie_ (Debug)                         11a, 11b
src/web/js/object.hpp/.cpp      (modifié) Box, BoxClass ; Fun Native/Bound ; Arr length_writable,
                                despecialiser ; Obj set_own_attributes (11c), set_own_value (12a),
                                has_index_keys (12b) ; Box::set_primitive_value (14) ;
                                set_prototype RETIRÉE                                                  11a-12b, 14
src/web/js/heap.hpp/.cpp        (modifié) new_box, new_native, new_bound ; époque Debug ; new_chunk     11a-12a
src/web/js/native.hpp           Coerce, Verif, Porteur, NativeId, NativeEntry, kNatives[],
                                kLiensDeConstructeurs[]                                                11b…15
src/web/js/natives_object.cpp   Object, Object.prototype                                               11b, 11c
src/web/js/natives_function.cpp Function.prototype (le natif vide), bind, toString                     11b, 11d
src/web/js/natives_string.cpp   String, String.prototype                                               11e
src/web/js/natives_number.cpp   Number, Boolean, Math, parseInt… URI, escape                           11f
src/web/js/natives_intrinsics.cpp  les %nom de l'amorce, Array et Array.isArray                       12a-12c
src/web/js/natives_json.cpp     %JsonParse, %JsonQuote                                                  13
src/web/js/natives_date.cpp     Date, Date.prototype                                                   14
src/web/js/natives_console.cpp  console.*                                                              15
src/web/js/opcode.hpp           (modifié) Tremplin, CallIntrinsic — EN FIN                             11b, 12a
src/web/js/ast.hpp, ast_parser.* (modifié) AstKind::Intrinsic ; drapeau d'amorce                      12a
src/web/js/compiler.hpp/.cpp    (modifié) CompileMode::{Function, Bootstrap}, compile_function         11d, 12a
src/web/js/native.cpp           native_value, native_heap_refusal (11b) ; native_throw (11c)            11b, 11c
src/web/js/chunk.hpp/.cpp       (modifié) noms_appeles, callee_name_at                                  12a
src/web/js/bootstrap.hpp        compile_bootstrap                                                       12a
src/web/js/builtins_boot.cpp    LA SOURCE de l'amorce (inline constexpr std::u16string_view)          12a-14
src/web/js/noms_connus.hpp      kNomsConnus[] (§12.2)                                                   12a
src/web/js/clock.hpp/.cpp       ScriptClock, RealScriptClock, real_clock()                              14
src/web/js/random.hpp/.cpp      RandomSource, KernelRandom, kernel_random()                             14
src/web/js/log_ring.hpp/.cpp    LogRing (kMaxLogLines, kMaxLogLineBytes)                               15
src/web/js/vm.hpp/.cpp          (modifié) le répartiteur, le tremplin, VmCoutures, O6                 11a…16
src/web/js/js.hpp               (modifié) chaque en-tête neuf
tests/js_eval.hpp               ev(), ev_err() partagés par les fichiers de test neufs                 10a
tests/tz_guard.hpp              TzGuard PARTAGÉ (les deux copies de test_golden/test_session y vont)  14
tests/test_web_js_vm.cpp        (modifié) trois ruptures PLANIFIÉES de la phase A : `with` sur une
                                primitive (11a), le `toString` planté sur Object.prototype (11b),
                                le message du refus nommé `o.m()` (12a)                             11a, 11b, 12a
tests/test_web_js_number.cpp  test_web_js_case.cpp  test_web_js_lib.cpp  test_web_js_string.cpp
tests/test_web_js_array.cpp  test_web_js_json.cpp  test_web_js_date.cpp  test_web_js_o6.cpp
tests/test_web_js_fuzz.cpp  test_web_js_test262.cpp
tests/vectors/test262/          le sous-ensemble vendu, ATTENTES.txt, PROVENANCE.txt                   17a
```

**L'ordre des tâches** suit les dépendances : 10a → 10b → 11a → 11b → 11c → 11d → 11e → 11f → 12a →
12b → 12c → 13 → 14 → 15 → 16 → 17a → 17b (dix-sept tâches). 10b ne dépend que de 10a pour la forme.

**L'ordre d'ENTRELACEMENT avec le satellite RegExp** (décision du contrôleur, 29 octobre 2026 ;
vingt-cinq tâches, celles du satellite en gras — son plan donne les dépendances une à une) :

> 10a → 10b → **R1** → **R2** → **R3** → 11a → 11b → 11c → 11d → 11e → 11f → 12a → 12b →
> **R4a** → **R4b** → **R5** → **R6a** → 12c → 13 → 14 → 15 → 16 → 17a → **R6b** → 17b

⚠️ **17b s'exécute APRÈS R6b** : elle clôt la phase en voyant le satellite livré.

---
### Task 10a : `number.hpp` — ToString et ToNumber sortis de vm.cpp, et la base

**Pourquoi d'abord** (§25.2, ligne 10) : la bibliothèque (`String(x)`, `toFixed`, `parseFloat`,
`JSON`) et le satellite en dépendent ; aujourd'hui `nombre_en_texte` et `texte_en_nombre` vivent
dans l'espace anonyme de `vm.cpp` (lignes 68-105 et 110-161) et aucun natif ne peut les appeler.

**Files :**
- Create : `src/web/js/number.hpp`, `src/web/js/number.cpp`, `tests/js_eval.hpp`,
  `tests/test_web_js_number.cpp`
- Modify : `src/web/js/vm.cpp` (retirer `nombre_en_texte`, `blanc`, `texte_en_nombre` de l'espace
  anonyme, inclure `number.hpp`), `src/web/js/js.hpp`

**Interfaces :**
- Consumes : rien de neuf (déplacement).
- Produces (neuves) : `nombre_en_texte`, `texte_en_nombre`, `nombre_en_base`, `est_blanc`.

```cpp
// src/web/js/number.hpp -- LES CONVERSIONS NOMBRE <-> TEXTE (§6.4 de la spec).
// FEUILLE : n'inclut que la bibliothèque standard. Extraites de vm.cpp (phase A),
// où l'espace anonyme les rendait inaccessibles aux natifs.
#pragma once
#include <string>
#include <string_view>

namespace sshos::web::js {

// ToString D'UN NOMBRE (ES5.1 §9.8.1). La PLUS COURTE écriture décimale qui se
// relit et, parmi les plus courtes, la plus proche ; exponentiel si n > 21 ou
// n <= -6, exposant sans zéro de remplissage, -0 -> "0". ⚠️ Pas `%.17g` : il
// rend 0.30000000000000004 pour 0.3 et 17 chiffres pour 2^-24 (§6.4).
[[nodiscard]] std::u16string nombre_en_texte(double d);

// ToNumber D'UNE CHAÎNE (ES5.1 §9.3.1) : blancs autour, vide -> 0, Infinity
// signé, hexadécimal sans signe, décimal ; tout le reste -> NaN. La grammaire
// est VÉRIFIÉE avant strtod, qui accepterait "inf", "nan" et "0x1p3".
[[nodiscard]] double texte_en_nombre(std::u16string_view s);

// Number.prototype.toString(radix) (ES5.1 §15.7.4.2), PRÉCONDITION 2 <= radix
// <= 36 ; radix 10 rend nombre_en_texte(d). La norme laisse l'algorithme libre
// pour radix != 10 ; retenu : celui de V8 (chiffres fractionnaires jusqu'à la
// précision du double, arrondi au pair) -- le même texte que les navigateurs.
[[nodiscard]] std::u16string nombre_en_base(double d, int radix);

// WhiteSpace (§7.2) OU LineTerminator (§7.3) : ce que trim(), ToNumber et
// parseInt sautent. ⚠️ U+FEFF en fait partie, U+180E non (ES5.1, Unicode 3).
[[nodiscard]] bool est_blanc(char16_t c);

}  // namespace sshos::web::js
```

**L'aide de test partagée** (créée ici, consommée par toutes les tâches suivantes) :

```cpp
// tests/js_eval.hpp -- ÉVALUER ET RENDRE EN TEXTE, PARTAGÉ par les fichiers de
// test de la phase B. Un en-tête de tests/ (pas un test_*.cpp : le glob ne le
// prend pas). N'inclut de web/ que web/js/js.hpp et web/engine/interrupt.hpp
// (couches.py, _test_js_interdit) : il n'inclut PAS harness.hpp, ses
// fonctions lèvent std::runtime_error (ruling de la phase A : REQUIRE ne
// compile que dans une fonction void).
#pragma once
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include "web/engine/interrupt.hpp"
#include "web/js/js.hpp"

namespace jstest {

// UTF-16 -> UTF-8 ; un substitut ISOLÉ devient U+FFFD (comme la frontière du pont).
inline std::string en_utf8(std::u16string_view s) {
  std::string r;
  for (size_t i = 0; i < s.size(); ++i) {
    uint32_t c = s[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
      c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00);
      ++i;
    } else if (c >= 0xD800 && c <= 0xDFFF) {
      c = 0xFFFD;
    }
    if (c < 0x80) r += static_cast<char>(c);
    else if (c < 0x800) { r += static_cast<char>(0xC0 | (c >> 6)); r += static_cast<char>(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { r += static_cast<char>(0xE0 | (c >> 12)); r += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                            r += static_cast<char>(0x80 | (c & 0x3F)); }
    else { r += static_cast<char>(0xF0 | (c >> 18)); r += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
           r += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); r += static_cast<char>(0x80 | (c & 0x3F)); }
  }
  return r;
}

// Une valeur en texte : nombres en %.17g (comme l'ev() de la phase A), chaînes
// en UTF-8 SANS guillemets. Pour comparer un nombre au texte de JS, écrire
// `'' + x` dans la source.
inline std::string texte(const sshos::web::js::Value& v) {
  using sshos::web::js::Type;
  switch (v.js_type()) {
    case Type::Undefined: return "undefined";
    case Type::Null: return "null";
    case Type::Bool: return v.as_bool() ? "true" : "false";
    case Type::Number: { char b[64]; std::snprintf(b, sizeof b, "%.17g", v.as_number()); return b; }
    case Type::String: return en_utf8(v.as_str()->view());
    case Type::Object: return "[object]";
    case Type::Function: return "[function]";
  }
  return "?";
}

// "THROW" / "INTERRUPTED" / "ABORT", ou la valeur en texte.
inline std::string ev(sshos::web::js::Vm& vm, std::u16string_view src) {
  using sshos::web::js::Completion;
  sshos::web::Interrupt in;
  const Completion c = vm.eval(src, in);
  switch (c.kind) {
    case Completion::Kind::Normal: return texte(c.value);
    case Completion::Kind::Throw: return "THROW";
    case Completion::Kind::Interrupted: return "INTERRUPTED";
    case Completion::Kind::Abort: return "ABORT";
  }
  return "?";
}

// Le MESSAGE d'une exception non rattrapée (« TypeError: … »), lu en données
// par describe_exception ; lève si la source NE lève PAS.
inline std::string ev_err(sshos::web::js::Vm& vm, std::u16string_view src) {
  using sshos::web::js::Completion;
  sshos::web::Interrupt in;
  const Completion c = vm.eval(src, in);
  if (c.kind != Completion::Kind::Throw) throw std::runtime_error("ev_err : la source n'a pas levé");
  return en_utf8(vm.describe_exception(c.value));
}

}  // namespace jstest
```

- [ ] **Step 1 : les cas** (`tests/test_web_js_number.cpp`) :

```cpp
// ToString / ToNumber DES NOMBRES (tâche 10a de la phase B). §6.4 de la spec.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web::js;
using jstest::en_utf8;

namespace {
std::string t(double d) { return en_utf8(nombre_en_texte(d)); }

// LA RÉFÉRENCE EXHAUSTIVE (§6.4) : précision par précision, TROIS candidats --
// le mantisse arrondi et ses voisins ±1 sur le dernier chiffre --, garder la
// première précision dont un candidat se relit. Lente et sûre : c'est elle que
// la forme livrée (std::to_chars) doit égaler en LONGUEUR.
int chiffres_les_plus_courts(double x) {
  char buf[64];
  for (int p = 1; p <= 17; ++p) {
    std::snprintf(buf, sizeof buf, "%.*e", p - 1, x);
    if (std::strtod(buf, nullptr) == x) return p;
    // Mantisse entière M (p chiffres) et exposant : essayer M-1 et M+1.
    const char* e = std::strchr(buf, 'e');
    std::string m;
    for (const char* q = buf; q < e; ++q) if (*q >= '0' && *q <= '9') m += *q;
    const long long M = std::atoll(m.c_str());
    for (long long v : {M - 1, M + 1}) {
      if (v <= 0) continue;
      std::string s = std::to_string(v);
      if (static_cast<int>(s.size()) != p) continue;   // une retenue change p : déjà vue
      std::string cand = s.substr(0, 1) + (p > 1 ? "." + s.substr(1) : std::string()) + e;
      if (std::strtod(cand.c_str(), nullptr) == x) return p;
    }
  }
  return 17;
}

// Les chiffres SIGNIFICATIFS d'un texte JS : sans signe, point, exposant, ni
// zéros de tête ou de queue (« 100 » compte 1, comme « 1e2 »).
int significatifs(const std::string& s) {
  std::string c;
  for (char ch : s) { if (ch == 'e') break; if (ch >= '0' && ch <= '9') c += ch; }
  const size_t a = c.find_first_not_of('0');
  if (a == std::string::npos) return 1;
  const size_t b = c.find_last_not_of('0');
  return static_cast<int>(b - a + 1);
}
}  // namespace

TEST(web_js_number_to_string_has_the_mandatory_cases) {
  CHECK_EQ(t(0.1 + 0.2), std::string("0.30000000000000004"));
  CHECK_EQ(t(1e20), std::string("100000000000000000000"));
  CHECK_EQ(t(1e21), std::string("1e+21"));                 // D.2 m27 : n = 22 > 21
  CHECK_EQ(t(1e-6), std::string("0.000001"));
  CHECK_EQ(t(1e-7), std::string("1e-7"));                  // jamais 1e-07
  CHECK_EQ(t(-0.0), std::string("0"));
  CHECK_EQ(t(std::nan("")), std::string("NaN"));
  CHECK_EQ(t(HUGE_VAL), std::string("Infinity"));
  CHECK_EQ(t(-HUGE_VAL), std::string("-Infinity"));
  CHECK_EQ(t(5e-324), std::string("5e-324"));
  CHECK_EQ(t(9007199254740992.0), std::string("9007199254740992"));
  CHECK_EQ(t(std::ldexp(1.0, -24)), std::string("5.960464477539063e-8"));    // 16 chiffres, pas 17
  CHECK_EQ(t(std::ldexp(1.0, -44)), std::string("5.684341886080802e-14"));
  CHECK_EQ(t(123.456), std::string("123.456"));
  CHECK_EQ(t(-1.5e-10), std::string("-1.5e-10"));
}

// ⚠️ L'ALLER-RETOUR NE SUFFIT PAS (§6.4) : il ne voit que la relecture, jamais
// la LONGUEUR. Ce cas compare la longueur à la recherche exhaustive sur TOUTES
// les puissances de deux (2^-1074 .. 2^1023 : 2 098 valeurs), où l'intervalle
// d'arrondi est asymétrique.
TEST(web_js_number_to_string_is_the_shortest_on_every_power_of_two) {
  int faux = 0, n = 0;
  for (int e = -1074; e <= 1023; ++e, ++n) {
    const double x = std::ldexp(1.0, e);
    const std::string s = t(x);
    if (std::strtod(s.c_str(), nullptr) != x || significatifs(s) != chiffres_les_plus_courts(x)) {
      if (faux++ < 3) std::printf("    2^%d : %s (attendu %d chiffres)\n", e, s.c_str(), chiffres_les_plus_courts(x));
    }
  }
  CHECK_EQ(n, 2098);
  CHECK_EQ(faux, 0);
}

TEST(web_js_number_to_string_is_the_shortest_on_drawn_doubles) {
  uint64_t s = 0x9E3779B97F4A7C15ULL;
  int faux = 0;
  for (int i = 0; i < 20000; ++i) {
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    double x;
    std::memcpy(&x, &s, sizeof x);
    if (!std::isfinite(x)) continue;
    const std::string r = t(x);
    if (std::strtod(r.c_str(), nullptr) != x || significatifs(r) != chiffres_les_plus_courts(x)) ++faux;
  }
  CHECK_EQ(faux, 0);
}

TEST(web_js_number_string_to_number_follows_the_grammar) {
  CHECK_EQ(texte_en_nombre(u" 12 "), 12.0);
  CHECK_EQ(texte_en_nombre(u""), 0.0);
  CHECK_EQ(texte_en_nombre(u"  7 ﻿ "), 7.0);
  CHECK_EQ(texte_en_nombre(u"0x1F"), 31.0);
  CHECK(std::isnan(texte_en_nombre(u"-0x1F")));      // l'hexadécimal n'a pas de signe
  CHECK(std::isnan(texte_en_nombre(u"1e")));
  CHECK(std::isnan(texte_en_nombre(u"inf")));         // strtod l'accepterait
  CHECK(std::isnan(texte_en_nombre(u"0x1p3")));
  CHECK_EQ(texte_en_nombre(u"-Infinity"), -HUGE_VAL);
  CHECK_EQ(texte_en_nombre(u".5"), 0.5);
  CHECK_EQ(texte_en_nombre(u"5."), 5.0);
  CHECK(std::isnan(texte_en_nombre(u".")));
  CHECK(est_blanc(u'﻿') && est_blanc(u' ') && !est_blanc(u'᠎') && !est_blanc(u'x'));
}

TEST(web_js_number_to_string_with_a_radix) {
  CHECK_EQ(en_utf8(nombre_en_base(255, 16)), std::string("ff"));
  CHECK_EQ(en_utf8(nombre_en_base(-255, 36)), std::string("-73"));
  CHECK_EQ(en_utf8(nombre_en_base(0.5, 2)), std::string("0.1"));
  CHECK_EQ(en_utf8(nombre_en_base(-0.5, 2)), std::string("-0.1"));
  CHECK_EQ(en_utf8(nombre_en_base(3.5, 16)), std::string("3.8"));
  CHECK_EQ(en_utf8(nombre_en_base(std::ldexp(1.0, 60), 2)), "1" + std::string(60, '0'));   // > 2^53 : EXACT
  CHECK_EQ(en_utf8(nombre_en_base(0, 7)), std::string("0"));
  CHECK_EQ(en_utf8(nombre_en_base(std::nan(""), 2)), std::string("NaN"));
  CHECK_EQ(en_utf8(nombre_en_base(-HUGE_VAL, 2)), std::string("-Infinity"));
  CHECK_EQ(en_utf8(nombre_en_base(0.1, 10)), std::string("0.1"));
  // En base 2 la relecture est EXACTE (chaque chiffre est une puissance de deux) :
  // le texte de 0.1 doit se relire en 0.1.
  const std::string b = en_utf8(nombre_en_base(0.1, 2));
  double v = 0;
  int pos = -1;
  for (size_t i = b.find('.') + 1; i < b.size(); ++i, --pos) if (b[i] == '1') v += std::ldexp(1.0, pos);
  CHECK_EQ(v, 0.1);
}

TEST(web_js_number_the_machine_still_writes_its_numbers) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"'' + (0.1 + 0.2)"), std::string("0.30000000000000004"));
  CHECK_EQ(jstest::ev(vm, u"'' + 1e21"), std::string("1e+21"));
  CHECK_EQ(jstest::ev(vm, u"+'  0x10 '"), std::string("16"));
}
```

- [ ] **Step 2 : rouge** (`nombre_en_base` n'existe pas ; la compilation échoue — c'est le rouge).
- [ ] **Step 3 : implémenter.** Déplacer les corps existants **sans les changer** (vm.cpp:68-105,
  110-161 ; `blanc` devient `est_blanc`). ⚠️ Le corps de `nombre_en_texte` appelle `large()`
  (vm.cpp:48, appel vm.cpp:104), que `vm.cpp` utilise encore ailleurs (vm.cpp:1007, 1701, 1745) :
  `number.cpp` reçoit **sa propre copie** de `large()` dans son espace anonyme, et `vm.cpp` **garde
  la sienne** (ne pas l'exporter : ce serait un nom public neuf). `nombre_en_base` : l'algorithme de V8
  (`DoubleToRadixCString`), donné ici parce que la condition d'arrêt EST le piège — s'arrêter sur
  `fraction == 0` imprime les 1 074 chiffres binaires exacts de 5e-324, s'arrêter à un nombre fixe
  de chiffres rend un texte qui ne se relit pas :

```cpp
std::u16string nombre_en_base(double d, int radix) {
  if (radix == 10 || std::isnan(d) || std::isinf(d) || d == 0) return nombre_en_texte(d);
  static constexpr char kChiffres[] = "0123456789abcdefghijklmnopqrstuvwxyz";
  // 1 100 cases de part et d'autre du point : 1 024 chiffres binaires de partie
  // entière au plus (2^1024), 1 074 de partie fractionnaire au plus.
  constexpr int kTaille = 2200;
  char buf[kTaille];
  int ent = kTaille / 2, frac = ent;
  const bool negatif = d < 0;
  if (negatif) d = -d;
  double entier = std::floor(d), fraction = d - entier;
  // ⚠️ LA CONDITION D'ARRÊT : la moitié de l'écart au double suivant -- on ne
  // produit de chiffres fractionnaires que tant qu'ils DISTINGUENT d de ses voisins.
  double delta = 0.5 * (std::nextafter(d, HUGE_VAL) - d);
  delta = std::max(std::nextafter(0.0, 1.0), delta);
  if (fraction >= delta) {
    buf[frac++] = '.';
    do {
      fraction *= radix;
      delta *= radix;
      const int chiffre = static_cast<int>(fraction);
      buf[frac++] = kChiffres[chiffre];
      fraction -= chiffre;
      // Arrondi au pair ; une retenue remonte les chiffres déjà écrits.
      if (fraction > 0.5 || (fraction == 0.5 && (chiffre & 1))) {
        if (fraction + delta > 1) {
          for (;;) {
            --frac;
            if (frac == kTaille / 2) { entier += 1; break; }   // la retenue passe le point
            const char c = buf[frac];
            const int v = c > '9' ? c - 'a' + 10 : c - '0';
            if (v + 1 < radix) { buf[frac++] = kChiffres[v + 1]; break; }
          }
          break;
        }
      }
    } while (fraction >= delta);
  }
  // Partie entière : au-delà de 2^53 les chiffres de poids faible ne sont pas
  // représentés -- des zéros, comme V8.
  while (std::ilogb(entier / radix) >= 53) { entier /= radix; buf[--ent] = '0'; }
  do {
    const double reste = std::fmod(entier, radix);
    buf[--ent] = kChiffres[static_cast<int>(reste)];
    entier = (entier - reste) / radix;
  } while (entier > 0);
  if (negatif) buf[--ent] = '-';
  return std::u16string(buf + ent, buf + frac);
}
```

  (⚠️ `std::ilogb(x) >= 53` est la traduction de `Double(x).Exponent() > 0` de V8 : l'exposant du
  significande ENTIER est positif dès que x ≥ 2^53. Si le cas `2^60` en base 2 rougit, c'est cette
  ligne.)
- [ ] **Step 4 : Release ET Debug, tout vert** (socle + 6 cas).
- [ ] **Step 5 : discrimination.** (a) Remplacer, dans `nombre_en_texte`, `std::to_chars(…,
  std::chars_format::scientific)` par `std::snprintf(buf, sizeof buf, "%.16e", x)` : le cas des
  puissances de deux **doit** rougir (et celui des tirages). (b) Remplacer la condition d'arrêt de
  `nombre_en_base` par `fraction > 0` : le cas « 0.1 en base 2 » doit rougir ou dépasser son délai
  — le dire. (c) Retirer le test `t.size() > 2 && t[0]=='0' && …` de l'hexadécimal :
  `0x1F` rougit.
- [ ] **Step 6 : vérifications.** Noms neufs (`nombre_en_texte`, `texte_en_nombre`,
  `nombre_en_base`, `est_blanc`) → 0 hors de `src/web/js/` ; `python3 tools/hermeticite.py` rc=0 ;
  `python3 tools/couches.py --strict` rc=0 (il voit `tests/js_eval.hpp` inclus par un
  `test_web_js*.cpp` : le dire s'il le refuse) ; `grep -n "nombre_en_texte\|texte_en_nombre"
  src/web/js/vm.cpp` → des appels, AUCUNE définition.
- [ ] **Step 7 : commit** — `feat(js): number.hpp, ToString et ToNumber sortis de la machine, et la base`.

---

### Task 10b : `case_table.hpp` GÉNÉRÉ, et la casse (§11.7)

**Pourquoi** (§11.7, D.2 m21) : un `toUpperCase()` qui laisse `é` et `ß` intacts rend un résultat
lisible et faux. La table est **de la donnée**, générée sur le patron exact de
`src/web/html/entities.hpp` (URL amont, SHA-256, date, compte). Le satellite RegExp consomme
`canonicaliser()` (sa tâche R3).

**Files :**
- Modify : `tools/vecteurs.py` (mode `--casse`)
- Create (GÉNÉRÉ) : `src/web/js/case_table.hpp`
- Create : `src/web/js/casse.hpp`, `src/web/js/casse.cpp`, `tests/test_web_js_case.cpp`
- Modify : `src/web/js/js.hpp`

**Sources amont, ÉPINGLÉES** (réseau disponible, vérifié par le contrôleur) — Unicode **15.1.0** :
`https://www.unicode.org/Public/15.1.0/ucd/UnicodeData.txt` et
`https://www.unicode.org/Public/15.1.0/ucd/SpecialCasing.txt`, téléchargées dans
`/var/tmp/casse/` (jamais `/tmp`). Le SHA-256 de chacune est **mesuré** et écrit en tête du fichier
généré ; ne recopier aucun chiffre de ce plan.

**Le générateur** (`python3 tools/vecteurs.py --casse UnicodeData.txt SpecialCasing.txt
src/web/js/case_table.hpp`) :
1. Lit les champs 12 (majuscule simple) et 13 (minuscule simple) d'`UnicodeData.txt` ; **ne garde
   que le BMP** (source ET cible ≤ U+FFFF) — ES5.1 §15.5.4.16 transfère les substituts tels quels.
   Une plage `First>`/`Last>` n'a pas de casse : ignorée.
2. Lit `SpecialCasing.txt` ; garde **les seules lignes SANS condition** (le cinquième champ vide :
   ni `Final_Sigma`, ni langue) — §11.7 et §20.1 n° 3. Une entrée inconditionnelle **remplace** le
   mapping simple de la même source pour la conversion de CHAÎNE (`ß` → `SS`, `İ` → `i̇`).
   Asserter que toutes les cibles sont dans le BMP (sinon : échec bruyant du générateur).
3. Compresse les mappings simples en **plages** `{debut, fin, delta, pas}` : `pas = 1` (toute la
   plage, même delta) ou `pas = 2` (alternance `Āā` : une source sur deux à partir de `debut`).
   Trie par `debut` ; asserter qu'aucune plage n'en chevauche une autre.
4. Écrit l'en-tête : `// GENERE PAR tools/vecteurs.py --casse -- NE PAS EDITER A LA MAIN.`, les
   deux URL, les deux SHA-256, `Converti le :`, les quatre comptes ; puis :

```cpp
#pragma once
#include <array>
#include <cstdint>

// ⚠️ `inline constexpr std::array`, TRIÉ, et une recherche dichotomique : JAMAIS
// une table construite au chargement (tout src/**/*.cpp est lié dans le démon).
namespace sshos::web::js::casse_table {
struct Plage { char16_t debut; char16_t fin; int32_t delta; uint8_t pas; };
struct Expansion { char16_t source; uint8_t n; char16_t cible[3]; };
inline constexpr std::array<Plage, /*N*/> kVersMajuscule = {{ /* … */ }};
inline constexpr std::array<Plage, /*N*/> kVersMinuscule = {{ /* … */ }};
// Les inconditionnels de SpecialCasing (cible de 1 à 3 unités), TRIÉS par source.
inline constexpr std::array<Expansion, /*N*/> kMajusculeEtendue = {{ /* … */ }};
inline constexpr std::array<Expansion, /*N*/> kMinusculeEtendue = {{ /* … */ }};
}  // namespace sshos::web::js::casse_table
```

  Relancer le générateur sur les mêmes entrées doit rendre un fichier **identique**
  (`git diff --exit-code src/web/js/case_table.hpp` après commit) — sauf la date : la date vient
  d'un argument optionnel `--date AAAA-MM-JJ`, à défaut d'aujourd'hui.

```cpp
// src/web/js/casse.hpp -- LA CASSE D'UNICODE, SANS LOCALE (§11.7, ES5.1
// §15.5.4.16-.19 et §15.10.2.8). Lit case_table.hpp (généré).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include "web/engine/interrupt.hpp"

namespace sshos::web::js {

enum class Casse : uint8_t { Ok, Interrompu, TropLongue };

// UNE CHAÎNE ENTIÈRE, avec les expansions INCONDITIONNELLES (ß -> SS, İ -> i̇).
// ⚠️ PAS de sigma final ni de règle turque : écart DÉLIBÉRÉ n° 3 (§20.1).
// Les unités de substitution sont recopiées telles quelles (ES5.1 §15.5.4.16).
// `out` est vidé puis rempli ; TropLongue dès que out dépasserait `max_unites`
// (l'appelant passe Str::kMaxLength et lève une RangeError) ; Interrompu sur
// in.stopped() (in.poll() toutes les 1 024 unités) -- `out` est alors indéfini.
[[nodiscard]] Casse vers_majuscules(std::u16string_view s, Interrupt& in, std::u16string& out,
                                    size_t max_unites);
[[nodiscard]] Casse vers_minuscules(std::u16string_view s, Interrupt& in, std::u16string& out,
                                    size_t max_unites);

// Canonicalize (ES5.1 §15.10.2.8), pour `/…/i` (satellite R3). ⚠️ DEUX clauses
// qu'un toUpperCase n'a pas (D.2 m21) : une majuscule de PLUS d'une unité est
// rejetée (ß reste ß), et un ch >= 128 dont la majuscule est < 128 reste ch
// (ſ U+017F ne se replie PAS sur S ; K U+212A n'a pas de majuscule distincte).
// ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est le satellite RegExp
// (tâche R3 de son plan) ; retirer cette mention à son arrivée.
[[nodiscard]] char16_t canonicaliser(char16_t ch);

}  // namespace sshos::web::js
```

- [ ] **Step 1 : les cas** (`tests/test_web_js_case.cpp`) :

```cpp
// LA CASSE (tâche 10b de la phase B, §11.7, D.2 m21).
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web;
using namespace sshos::web::js;
using jstest::en_utf8;

namespace {
std::string maj(std::u16string_view s) {
  Interrupt in; std::u16string o;
  if (vers_majuscules(s, in, o, Str::kMaxLength) != Casse::Ok) return "ECHEC";
  return en_utf8(o);
}
std::string min(std::u16string_view s) {
  Interrupt in; std::u16string o;
  if (vers_minuscules(s, in, o, Str::kMaxLength) != Casse::Ok) return "ECHEC";
  return en_utf8(o);
}
}  // namespace

TEST(web_js_case_maps_beyond_ascii) {
  CHECK_EQ(maj(u"été"), std::string("ÉTÉ"));
  CHECK_EQ(min(u"ÉTÉ"), std::string("été"));
  CHECK_EQ(maj(u"abc-XYZ"), std::string("ABC-XYZ"));
  CHECK_EQ(min(u"Ǆǅ"), std::string("ǆǆ"));   // Ǆ ǅ -> ǆ ǆ
  CHECK_EQ(maj(u"ǅ"), std::string("Ǆ"));
  CHECK_EQ(maj(u"āă"), std::string("ĀĂ"));   // une plage À PAS 2
}

TEST(web_js_case_applies_the_unconditional_expansions) {
  CHECK_EQ(maj(u"ß"), std::string("SS"));
  CHECK_EQ(maj(u"straße"), std::string("STRASSE"));
  CHECK_EQ(maj(u"ﬀ"), std::string("FF"));                  // ﬀ
  CHECK_EQ(maj(u"ŉ"), std::string("ʼN"));             // ŉ -> ʼN
  CHECK_EQ(min(u"İ"), std::string("i̇"));             // İ -> i̇ (DEUX unités)
}

TEST(web_js_case_does_not_apply_conditional_mappings) {
  // ÉCART DÉLIBÉRÉ n° 3 (§20.1) : pas de sigma final.
  CHECK_EQ(min(u"ΑΣ"), std::string("ασ"));   // ΑΣ -> ασ, pas ας
  CHECK_EQ(min(u"I"), std::string("i"));                         // pas de règle turque
}

TEST(web_js_case_leaves_surrogates_alone_as_es51_says) {
  CHECK_EQ(maj(u"\U00010428"), std::string("\U00010428"));       // ES5.1 §15.5.4.16
  Interrupt in; std::u16string o;
  REQUIRE(vers_majuscules(std::u16string(1, char16_t(0xD800)), in, o, 10) == Casse::Ok);
  CHECK(o.size() == 1 && o[0] == 0xD800);                         // isolé : recopié
}

TEST(web_js_case_canonicalize_has_its_two_clauses) {
  CHECK(canonicaliser(u'k') == u'K');
  CHECK(canonicaliser(u'é') == u'É');
  CHECK(canonicaliser(u'ſ') == u'ſ');   // ſ : majuscule S < 128, ch >= 128
  CHECK(canonicaliser(u'ı') == u'ı');   // ı : idem
  CHECK(canonicaliser(u'K') == u'K');   // K (Kelvin) : déjà majuscule
  CHECK(canonicaliser(u'ß') == u'ß');   // ß : majuscule de DEUX unités
  CHECK(canonicaliser(u'1') == u'1');
}

TEST(web_js_case_is_bounded_and_interruptible) {
  Interrupt in; std::u16string o;
  CHECK(vers_majuscules(u"ßßß", in, o, 5) == Casse::TropLongue);   // 6 > 5
  CHECK(vers_majuscules(u"ßß", in, o, 4) == Casse::Ok);
  const std::u16string grand(1u << 20, u'a');
  int appels = 0;
  Interrupt stop([&] { return ++appels == 2; });
  CHECK(vers_minuscules(grand, stop, o, Str::kMaxLength) == Casse::Interrompu);
  CHECK(appels >= 2);
}
```

- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : implémenter.** Générer la table (étape ci-dessus), puis `casse.cpp` : recherche
  dichotomique dans `kMajusculeEtendue` (expansion) puis dans `kVersMajuscule` (plage contenant
  `u`, et pour `pas == 2` seulement si `(u - debut) % 2 == 0`) ; une unité hors table est recopiée.
  `canonicaliser(ch)` : `vers_majuscules` d'UNE unité (expansion comprise) ; longueur ≠ 1 → `ch` ;
  sinon `cu` ; `ch >= 128 && cu < 128` → `ch` ; sinon `cu`. Un `static_assert` constexpr vérifie
  que chaque table est triée (une boucle constexpr sur `std::array`, comme `rang_juste()` de 11b).
- [ ] **Step 4 : Release ET Debug.**
- [ ] **Step 5 : discrimination.** (a) Ne pas consulter `kMajusculeEtendue` : `ß` rougit. (b)
  Retirer la clause `ch >= 128 && cu < 128` : `ſ` et `ı` rougissent. (c) Retirer la clause
  « longueur ≠ 1 » : `ß` (canonicaliser) rougit. (d) Ignorer `pas` : la plage `āă` rougit. (e)
  Retirer `in.poll()` : le cas d'interruption rougit.
- [ ] **Step 6 : vérifications.** `nm build-release/CMakeFiles/sshos_core.dir/src/web/js/casse.cpp.o
  | grep _GLOBAL__sub_I_` → vide ; le générateur relancé → `git diff --exit-code` sur la table ;
  noms neufs (`Casse`, `vers_majuscules`, `vers_minuscules`, `canonicaliser`, `casse_table`) → 0 ;
  `hermeticite.py`, `couches.py --strict`. **Rapporter** : la taille du `.hpp` généré, les quatre
  comptes, et la taille du `.o` (la table est dans le démon).
- [ ] **Step 7 : commit** — `feat(js): la table de casse generee depuis Unicode 15.1, et canonicaliser`.

---
### Task 11a : la cellule `Box`, et les primitives qui ont enfin leurs prototypes

**Pourquoi d'abord** : `"abc".indexOf` (11e), `(3).toFixed` (11f) et `new Number(3)` exigent les
trois prototypes à valeur primitive (ES5.1 §15.5.4, §15.7.4, §15.6.4 : ce sont eux-mêmes des objets
`String`, `Number`, `Boolean`), et `Object.prototype.toString` (11b) exige une `[[Class]]` —
§6.2 : « `Box : Obj` — une valeur primitive et un nom de classe ». Cette tâche ne pose **aucun
natif** : tout y est observable par des méthodes que le script pose lui-même.

**Files :**
- Modify : `src/web/js/value.hpp` (`CellKind::Box`), `src/web/js/object.hpp/.cpp` (`Box`,
  `BoxClass`), `src/web/js/heap.hpp/.cpp` (`new_box`, les deux `switch`), `src/web/js/vm.hpp/.cpp`
- Create : `tests/test_web_js_lib.cpp`
- Modify : `tests/test_web_js_vm.cpp` (le cas `with` sur une primitive, lignes 1191-1200, RÉÉCRIT)

**Interfaces :**
- Consumes : `Heap::allouer/enfiler` (privées), `Vm::trouver`, `lire`, `ecrire`, `supprimer`,
  `push_frame`, `op_for_in_prepare`, `op_for_in_next`, `creer_fonction`, `make_error` (vm.cpp).
- Produces : `CellKind::Box`, `BoxClass`, `class Box`, `Heap::new_box` ; `Intrinsics::{string_proto,
  number_proto, boolean_proto}` ; `Vm::envelopper` (privée).

```cpp
// value.hpp -- la ligne de l'énumération, SEULE modifiée :
enum class CellKind : uint8_t { Str, Env, Obj, Arr, Chunk, Fun, Args, Box };
```

```cpp
// object.hpp -- APRÈS la classe Args. ⚠️ ES5.1 §8.6.2 : [[Class]] n'est
// observable que par Object.prototype.toString (11b) ; c'est la seule raison
// d'être de Math et Json ici (un objet ordinaire porteur d'une classe).
enum class BoxClass : uint8_t { Number, String, Boolean, Date, Error, Math, Json };

// UNE VALEUR PRIMITIVE ET UNE CLASSE (§6.2). `new Number(3)`, l'enveloppe de
// ToObject, les prototypes String/Number/Boolean, chaque objet d'erreur
// (BoxClass::Error, primitive undefined), Math, JSON, et une Date (tâche 14).
// ⚠️ UNE Box String A DES PROPRIÉTÉS PROPRES VIRTUELLES (ES5.1 §15.5.5.1-.2) :
// `length` et les indices < length, de DONNÉES, non inscriptibles, non
// configurables (les indices énumérables, `length` non) -- comme `length` d'un
// Arr, elles ne sont PAS dans props_ : trouver(), ecrire(), supprimer() et
// for-in les connaissent par leur nom.
class Box final : public Obj {
 public:
  [[nodiscard]] BoxClass box_class() const { return classe_; }
  [[nodiscard]] const Value& primitive_value() const { return prim_; }

 private:
  friend class Heap;
  Box(Obj* proto, Value prim, BoxClass k) : Obj(CellKind::Box, proto), prim_(prim), classe_(k) {}
  ~Box() = default;   // privé : seul Heap détruit
  Value prim_;        // TRACÉE (une Str pour String)
  BoxClass classe_;
};
```

```cpp
// heap.hpp -- dans la liste des fabriques, après new_arguments :
  // UNE BOX (§6.2). ⚠️ Le prototype est un PARAMÈTRE, et la signature diverge de
  // la spec (§10 : `new_box(Value prim, BoxClass k)`) : le tas ne connaît pas
  // les intrinsèques -- ils appartiennent à la Vm, comme pour new_object().
  [[nodiscard]] Box* new_box(Obj* prototype, Value primitive, BoxClass k);
```

```cpp
// vm.hpp -- Intrinsics, ENTIÈRE après cette tâche :
struct Intrinsics {
  Obj* object_proto = nullptr;
  Obj* function_proto = nullptr;
  // ⚠️ UN Arr (ES5.1 §15.4.4 : « The Array prototype object is itself an
  // array ») -- vm.cpp:244 le créait par new_object jusqu'à la phase B.
  Obj* array_proto = nullptr;
  Obj* string_proto = nullptr;     // Box(String, "")   -- ES5.1 §15.5.4
  Obj* number_proto = nullptr;     // Box(Number, +0)   -- ES5.1 §15.7.4
  Obj* boolean_proto = nullptr;    // Box(Boolean, false) -- ES5.1 §15.6.4
  // Box(Error, undefined) : « itself an Error object » (ES5.1 §15.11.4).
  std::array<Obj*, static_cast<size_t>(ErrorKind::kCount)> error_proto{};
  Fun* eval = nullptr;
};

// vm.hpp -- section privée, à côté de creer_fonction :
  // ToObject D'UNE PRIMITIVE (ES5.1 §9.9) -- jamais null/undefined (l'appelant
  // a levé avant). nullptr au plafond du tas. N'exécute jamais de JS.
  [[nodiscard]] Box* envelopper(const Value& primitive);
```

**Les sites de `vm.cpp`, un par un** (chacun a son cas : ci-dessous, ou — pour ce qu'un script
n'atteint que par `String.prototype`/`Number.prototype` (sites 2, 4, 5, 7) — en **11e** et **11f**,
où ces globals existent ; cette tâche n'a aucun cas qui dépend d'une tâche ultérieure) :
1. **Le constructeur** : `array_proto` par `new_array(object_proto)` ; les trois Box
   prototypes ; les sept prototypes d'erreur par `new_box(…, Value(), BoxClass::Error)` (au lieu
   de `new_object`) ; `eval` reçoit `length = 1` (non inscriptible, non énumérable, non
   configurable : drapeaux `0`) ; tracer les trois neufs dans `trace_roots`.
2. **`lire()`** (vm.cpp:1077-1119) : une chaîne cherche sur `string_proto`, un nombre sur
   `number_proto`, un booléen sur `boolean_proto` — **sans enveloppe** (§6.2), `this` = la
   primitive. Et l'indice d'une **Box String** (porteur Box String, `prop == nullptr`, clé
   d'indice) : `trouver` le dit présent sans valeur ; `lire` — **seul** consommateur de cette
   valeur — fabrique l'unité (`new_string` d'une unité, `refus_du_tas()` au plafond).
3. **`trouver()`** (vm.cpp:1054) : une Box String répond à `length` (valeur = longueur, `prop`
   nul) et à un indice `< length` (`present`, `prop` nul, valeur `undefined` : voir 2).
4. **`ecrire()`** : écrire `length` ou un indice `< length` d'une Box String — propre OU HÉRITÉE
   (le `trouver(o->prototype())` de vm.cpp:1159 rend `prop == nullptr` : aujourd'hui il retombe sur
   `add_own`) — est **ignoré** (non inscriptible, non strict).
5. **`supprimer()`** : `length` ou un indice d'une Box String → `0` (non configurable).
6. **`op_for_in_prepare()`/`op_for_in_next()`** : une Box String se parcourt comme une chaîne (sa
   partie « dense » paresseuse est `[0, length)`, toujours présente) puis ses propriétés propres,
   puis la chaîne des prototypes.
7. **`push_frame()`** (vm.cpp:709-710) : ES5.1 §10.4.3 étape 3 — code de fonction NON strict (le
   seul, §5.3) : un `this` primitif est **enveloppé** (`envelopper`) ; `Empile::Tas` au plafond (la
   trame n'est pas poussée : rejouable). Une fléchée garde son `this` lexical.
8. **`PushWith`** (vm.cpp:1857-1866) : le refus « ⚠️ RETIRÉ PAR LA PHASE B » **disparaît** ; une
   primitive est enveloppée (`refus_du_tas()` au plafond, avant tout effet).
9. **`creer_fonction()`** (vm.cpp:1030-1049) : CHAQUE fonction de script reçoit `length` = le
   nombre de ses paramètres, drapeaux `0`, **posée AVANT `prototype`** (l'ordre de
   `getOwnPropertyNames` des navigateurs : `["length", …, "prototype"]`) — §12.9, ligne 3.
10. **`make_error()`** : `new_box(error_proto[k], Value(), BoxClass::Error)`.

- [ ] **Step 1 : les cas** (`tests/test_web_js_lib.cpp`, fichier neuf de la bibliothèque) :

```cpp
// LA BIBLIOTHÈQUE (phase B du J3) -- les cellules Box, les natifs, Object,
// Function. Les familles volumineuses ont leur fichier (string, array, json,
// date). N'inclut que harness.hpp et js_eval.hpp.
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web;
using namespace sshos::web::js;
using jstest::ev;
using jstest::ev_err;

// ⚠️ LES CAS QUI LISENT `String.prototype` / `Number.prototype` NE SONT PAS ICI :
// ces EXPRESSIONS exigent les globals `String` (11e) et `Number` (11f), et un
// script n'a aucun autre chemin vers ces prototypes (ni `Object.getPrototypeOf`,
// 11c). Ils vivent dans 11e (test_web_js_string.cpp) et 11f
// (test_web_js_number.cpp) -- sites 2, 3, 4, 5 et 7 ci-dessus.
TEST(web_js_lib_a_primitive_is_read_without_a_wrapper) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var b = true; b.k"), std::string("undefined"));
  // L'ACCÈS SANS ENVELOPPE (§6.2) : mille lectures n'allouent pas mille Box.
  const size_t avant = h.cells_for_tests();
  CHECK_EQ(ev(vm, u"var n = 0; for (var i = 0; i < 1000; i++) n += 'xy'.length; n"), std::string("2000"));
  CHECK(h.cells_for_tests() < avant + 100);
}

TEST(web_js_lib_with_on_a_primitive_wraps_it) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var r; with ('abc') { r = length } r"), std::string("3"));
  CHECK_EQ(ev(vm, u"with (null) {}"), std::string("THROW"));
}

TEST(web_js_lib_every_function_has_a_fixed_length) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"(function(a, b, c){}).length"), std::string("3"));
  CHECK_EQ(ev(vm, u"function f(a){} f.length = 9; var d = delete f.length; '' + f.length + d"),
           std::string("1false"));
  CHECK_EQ(ev(vm, u"var k = ''; for (var p in f) k += p; k"), std::string(""));   // ni length ni prototype
  CHECK_EQ(ev(vm, u"eval.length"), std::string("1"));
  CHECK_EQ(ev(vm, u"((a, b) => 0).length"), std::string("2"));
}

// §12.9 : UN CAS PAR LIGNE du tableau des attributs porteurs (lastIndex : satellite).
TEST(web_js_lib_the_load_bearing_attributes_of_section_12_9) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function g(){} var p = g.prototype; g.prototype = 1;"
                  u" '' + (delete g.prototype) + (g.prototype === 1)"), std::string("falsetrue"));   // inscriptible, non configurable
  CHECK_EQ(ev(vm, u"function k(){} var s = ''; for (var x in k) s += x; s"), std::string(""));         // non énumérable
  CHECK_EQ(ev(vm, u"'' + (delete [].length)"), std::string("false"));
}

TEST(web_js_lib_array_prototype_is_an_array_and_errors_are_error_boxes) {
  Heap h;
  Vm vm(h);
  REQUIRE(vm.intrinsics().array_proto->cell_kind() == CellKind::Arr);
  Interrupt in;
  const Completion c = vm.eval(u"null.x", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  REQUIRE(c.value.as_obj()->cell_kind() == CellKind::Box);
  CHECK(static_cast<Box*>(c.value.as_obj())->box_class() == BoxClass::Error);
  CHECK(vm.describe_exception(c.value).find(u"TypeError") == 0);
}

// La Box est ici atteinte par `with` (le seul chemin sans le global `String`) ;
// le pendant par une méthode posée sur String.prototype vit en 11e
// (web_js_string_a_string_box_survives_the_gc_torture).
TEST(web_js_lib_boxes_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var s = 0; for (var i = 0; i < 40; i++) { with ('a' + i) { s += length } }"
                  u" var r; with ('xyz') { r = length } s + r"), std::string("113"));
  CHECK(h.collections_for_tests() > 100);
}
```

  (Somme du dernier cas : `('a'+i).length` vaut 2 pour i < 10 et 3 sinon : 10×2 + 30×3 = 110,
  plus `r` = 3 — DEUX NOMBRES, donc 113. Vérifier l'arithmétique au rouge.)

  Et **réécrire** `tests/test_web_js_vm.cpp:1191-1200` : le refus nommé « `with` sur une primitive
  arrive avec les enveloppes (phase B) » devient le résultat réel (`with ('ab') { length }` → 2) —
  le dire au rapport, c'est une rupture planifiée.
- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : implémenter.** `CellKind::Box` d'abord, **constater que `heap.cpp` ne compile
  plus** (`-Wswitch -Werror` : `detruire` et `tracer_enfants`), écrire leurs branches (props_,
  index_ et `prim_`), puis les dix sites.
- [ ] **Step 4 : Release ET Debug ; recenser** les cas de la phase A qui rougissent (attendu : le
  seul cas `with`) et dire, pour chacun, pourquoi.
- [ ] **Step 5 : discrimination.** (d) Ne pas tracer `prim_` : le cas de torture DOIT rapporter
  sous ASan (le dire s'il ne le fait pas : la sonde serait aveugle). (e) Retirer `length` de
  `creer_fonction` : le cas `length` rougit. (f) Retirer l'enveloppe de `PushWith` : le cas `with`
  rougit. ⚠️ Les discriminations (a) `push_frame`, (b) `lire` et (c) `ecrire` sur une Box String
  se font en **11e** (et 11f pour `Number`), avec les cas qui les exercent.
- [ ] **Step 6 : vérifications.** Noms neufs (`Box`, `BoxClass`, `box_class`, `primitive_value`,
  `new_box`, `envelopper`) → 0 ; `hermeticite.py`, `couches.py --strict`.
- [ ] **Step 7 : commit** — `feat(js): la cellule Box, les prototypes des primitives, with et this enveloppes`.

---

### Task 11b : le répartiteur des natifs — `native.hpp`, la conversion par le répartiteur, l'époque Debug

**C'est la tâche la plus porteuse de la phase.** Trois pièges y sont donnés en entier : la
conversion **en place** des opérandes d'un natif, reprenable (§9.2, §9.4) ; l'appel interne d'un
natif rendu SANS trame ; et l'époque Debug qui rend la discipline « allouer d'abord » vérifiable
(R6).

**Files :**
- Create : `src/web/js/native.hpp`, `src/web/js/native.cpp` (les trois aides), 
  `src/web/js/natives_object.cpp`, `src/web/js/natives_function.cpp`
- Modify : `src/web/js/value.hpp` (`Cell::serie_`, Debug), `src/web/js/object.hpp/.cpp`
  (`FunForm::Native`, `Fun::native_index`, les mutateurs EXISTANTS comptent l'époque),
  `src/web/js/heap.hpp/.cpp` (`new_native`, l'époque), `src/web/js/vm.hpp/.cpp`, `src/web/js/js.hpp`
- Test : `tests/test_web_js_lib.cpp` ; `tests/test_web_js_vm.cpp` (le cas
  `web_js_vm_an_outer_variable_survives_a_tostring_planted_on_object_prototype`, RÉÉCRIT : Step 4)

⚠️ **Nés AILLEURS, dans la tâche de leur premier appelant de production** (aucun natif de 11b ne
les appelle) : `Obj::set_own_attributes`, `native_throw`, `Vm::to_object_for_natives` et
l'accesseur public `Vm::atome()` → **11c** ; `Obj::set_own_value` → **12a** (`%Install`).

**Interfaces (résumé) :**
- Consumes : `Box`, `BoxClass`, `Vm::envelopper`, `Intrinsics::{array_proto, string_proto,
  number_proto, boolean_proto}` (11a) ; `to_primitive`, `en_chaine`, `primitive_en_nombre`,
  `lever`, `refus_du_tas`, `tas_epuise` (vm.cpp, phase A).
- Produces : `native.hpp` ci-dessous (`Coerce`, `Verif`, `Porteur`, `NativeId`, `NativeEntry`,
  `kNatives`, `kLiensDeConstructeurs`, `native_value`, `native_heap_refusal`) ;
  `Vm::appeler_natif(…, bool operandes_en_place, …)`, `convertir_operande`, `convertir_sans_js`,
  `installer_natifs`, `porteurs_` (initialisés ici) ; `Heap::new_native` ; l'époque Debug
  (`note_write`, `mark_instruction_start`, `write_epoch`) ; `native_counts_for_tests`.

**Interfaces — `native.hpp`, ENTIER (chaque tâche suivante y ajoute ses natifs EN FIN, avant
`kCount`, avec leur déclaration et leur ligne) :**

```cpp
// src/web/js/native.hpp -- LES NATIFS C++ (§9.5 de la spec) : le vocabulaire de
// conversion, la table, et la déclaration de chaque natif. ⚠️ C'EST LA SEULE
// DÉFINITION de NativeEntry et de kNatives.
//
// ⚠️ LÉGER PAR CONSTRUCTION (R9) : il n'inclut que value.hpp et
// web/engine/interrupt.hpp, et DÉCLARE D'AVANCE Vm, Completion et ErrorKind --
// le pont (phase C) l'inclura pour `Coerce` sans tirer la machine. C'est
// vm.hpp qui inclut native.hpp, jamais l'inverse.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>
#include "web/engine/interrupt.hpp"
#include "web/js/value.hpp"

namespace sshos::web::js {

class Vm;
struct Completion;
enum class ErrorKind : uint8_t;

// LE VOCABULAIRE DE CONVERSION -- UN SEUL, deux porteurs : NativeEntry (ici) et
// Foreign::arg_spec (phase C, §13.1). Appliqué par le RÉPARTITEUR (vm.cpp) avec
// le mécanisme de trame du §9.4, JAMAIS par le natif.
//  - ToString / ToNumber : un OBJET passe par ToPrimitive (indication String /
//    Number : du JS peut tourner), puis la primitive est convertie. ⚠️ UN
//    ARGUMENT `undefined` (ou absent) N'EST PAS CONVERTI : le natif le reçoit
//    tel quel et applique la règle de la norme -- `slice(0, undefined)` prend
//    la longueur, `slice(0, NaN)` prend 0, et après ToNumber les deux seraient
//    NaN. Le natif convertit lui-même undefined quand la norme le veut
//    (`indexOf(undefined)` cherche "undefined") -- c'est pur, sans JS.
//  - ToString sur le RECEVEUR inclut CheckObjectCoercible : null/undefined ->
//    TypeError nommée (ES5.1 §15.5.4.x, étape 1).
//  - ToObject : une primitive -> une Box ; null/undefined -> TypeError. Jamais de JS.
enum class Coerce : uint8_t { None, ToString, ToNumber, ToObject };

// LE CONTRÔLE DE TYPE DU RECEVEUR, fait par le répartiteur AVANT toute conversion
// d'argument (ES5.1 §15.7.4.6-.7 : « Let x be this Number value » est l'étape 1).
// Pur ; une primitive OU une Box de la bonne classe passe ; TypeError nommée
// sinon (« Number.prototype.toPrecision exige un nombre »).
enum class Verif : uint8_t { Aucune, Nombre, Chaine, Booleen, Date, Fonction };

// OÙ L'INSTALLATEUR (Vm::installer_natifs) POSE UN NATIF. `Intrinseque` : un
// `%nom` de l'amorce (12a), posé NULLE PART -- le compilateur d'amorce le
// résout par son nom. `Special` : créé à part par le constructeur de la Vm.
// Un porteur de la forme « …Ctor » est DÉFINI par une ligne antérieure (le
// constructeur lui-même, champ `definit`) : vérifié par static_assert.
enum class Porteur : uint8_t {
  Aucun, Special, Intrinseque, Global,
  ObjectCtor, ObjectProto, FunctionProto, ArrayCtor, ArrayProto,
  StringCtor, StringProto, NumberCtor, NumberProto, BooleanCtor, BooleanProto,
  Math, Json, DateCtor, DateProto, Console,
  kCount
};
inline constexpr size_t kPorteurCount = static_cast<size_t>(Porteur::kCount);

// Le nom d'un porteur tel que l'amorce l'écrit (`%Install("ArrayProto", …)`) et
// tel qu'un message le rend (« Array.prototype »). Taille déduite (§6.3).
struct NomDePorteur { std::u16string_view amorce; std::u16string_view affiche; };
inline constexpr NomDePorteur kNomsDePorteurs[] = {
  {u"", u""}, {u"", u""}, {u"", u""}, {u"Global", u""},
  {u"ObjectCtor", u"Object"}, {u"ObjectProto", u"Object.prototype"},
  {u"FunctionProto", u"Function.prototype"}, {u"ArrayCtor", u"Array"},
  {u"ArrayProto", u"Array.prototype"}, {u"StringCtor", u"String"},
  {u"StringProto", u"String.prototype"}, {u"NumberCtor", u"Number"},
  {u"NumberProto", u"Number.prototype"}, {u"BooleanCtor", u"Boolean"},
  {u"BooleanProto", u"Boolean.prototype"},
  {u"Math", u"Math"}, {u"Json", u"JSON"}, {u"DateCtor", u"Date"},
  {u"DateProto", u"Date.prototype"}, {u"Console", u"console"},
};
static_assert(std::size(kNomsDePorteurs) == kPorteurCount, "un porteur sans son nom NE COMPILE PAS");

using Native = Completion (*)(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt& in);

// UNE LIGNE PAR NATIF ; son rang EST son NativeId (static_assert ci-dessous).
// Chaque tâche ajoute les siens EN FIN, juste avant kCount.
enum class NativeId : uint16_t {
  FunctionPrototype,      // Function.prototype lui-même : rend undefined (ES5.1 §15.3.4)
  ObjectProtoToString,    // ES5.1 §15.2.4.2
  kCount
};

struct NativeEntry {
  NativeId id;                     // = son rang dans kNatives
  Porteur porteur;
  std::u16string_view nom;         // la propriété posée (ou l'intrinsèque, sans `%`)
  Native fn;                       // [[Call]]
  Native construire;               // [[Construct]] ; nullptr : TypeError « … n'est pas un constructeur »
  uint8_t arite;                   // la propriété `length` (non inscriptible, §12.9)
  Verif receveur_verifie;
  Coerce receveur;
  std::array<Coerce, 7> arguments; // 7 : Date.UTC et new Date(y, m, d, h, mi, s, ms)
  Coerce reste;                    // au-delà du 7e : Math.max(…), concat(…)
  // ALLOUER D'ABORD, ÉCRIRE ENSUITE tenu (R6) : un refus du tas se REJOUE
  // (refus_du_tas). Faux : Abort(Heap) direct (tas_epuise), et le natif est
  // ajouté à la liste des exceptions nommées du §9.2.
  bool rejouable;
  Porteur definit;                 // un constructeur DÉFINIT son porteur ; sinon Aucun
};

// --- les natifs : déclarés ici, définis dans natives_*.cpp ---------------------
Completion nat_function_prototype(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_proto_to_string(Vm&, const Value&, const Value*, size_t, Interrupt&);

inline constexpr NativeEntry kNatives[] = {
  {NativeId::FunctionPrototype, Porteur::Special, u"", nat_function_prototype, nullptr, 0,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectProtoToString, Porteur::ObjectProto, u"toString", nat_object_proto_to_string, nullptr, 0,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
};
inline constexpr size_t kNativeCount = std::size(kNatives);
static_assert(kNativeCount == static_cast<size_t>(NativeId::kCount), "un NativeId sans sa ligne NE COMPILE PAS");

// ⚠️ LA TAILLE DÉDUITE FERME LA LIGNE MANQUANTE, PAS DEUX LIGNES INVERSÉES (la
// leçon de opcode.hpp) : chaque ligne porte son id, et l'id doit être son rang.
constexpr bool natifs_bien_ranges() {
  for (size_t i = 0; i < kNativeCount; ++i)
    if (static_cast<size_t>(kNatives[i].id) != i) return false;
  return true;
}
static_assert(natifs_bien_ranges(), "une ligne de kNatives déplacée ou permutée");

constexpr bool est_un_porteur_de_constructeur(Porteur p) {
  return p == Porteur::ObjectCtor || p == Porteur::ArrayCtor || p == Porteur::StringCtor ||
         p == Porteur::NumberCtor || p == Porteur::BooleanCtor || p == Porteur::DateCtor;
}
// Un natif posé sur `Object` (Object.keys) suit la ligne qui CRÉE `Object`.
constexpr bool porteurs_definis_avant() {
  for (size_t i = 0; i < kNativeCount; ++i) {
    if (!est_un_porteur_de_constructeur(kNatives[i].porteur)) continue;
    bool vu = false;
    for (size_t j = 0; j < i && !vu; ++j) vu = kNatives[j].definit == kNatives[i].porteur;
    if (!vu) return false;
  }
  return true;
}
static_assert(porteurs_definis_avant(), "un natif statique avant son constructeur");

// LE LIEN CONSTRUCTEUR <-> PROTOTYPE (ES5.1 §15.2.3.1, §15.4.3.1, §15.5.3.1,
// §15.6.3.1, §15.7.3.1, §15.9.4.1 ; et les §15.x.4.1 pour `constructor`). Pour la
// ligne de kNatives dont `definit` vaut `ctor`, l'installateur pose
// `C.prototype = porteurs_[proto]` (drapeaux 0 : ni inscriptible, ni énumérable,
// ni configurable) et `porteurs_[proto].constructor = C` (kWritable | kConfigurable).
// Une ligne de cette table sans ligne `definit` correspondante (le constructeur
// d'une tâche ultérieure) n'a aucun effet. Taille déduite (§6.3).
struct LienDeConstructeur { Porteur ctor; Porteur proto; };
inline constexpr LienDeConstructeur kLiensDeConstructeurs[] = {
  {Porteur::ObjectCtor, Porteur::ObjectProto},   {Porteur::ArrayCtor, Porteur::ArrayProto},
  {Porteur::StringCtor, Porteur::StringProto},   {Porteur::NumberCtor, Porteur::NumberProto},
  {Porteur::BooleanCtor, Porteur::BooleanProto}, {Porteur::DateCtor, Porteur::DateProto},
};

// --- les aides des natifs (native.cpp) ------------------------------------------
// ⚠️ `native_throw` (lever une erreur NOMMÉE) naît en 11c, avec son premier appelant
// (`figer`) : la déclaration anticipée d'ErrorKind ci-dessus est pour elle.
[[nodiscard]] Completion native_value(const Value& v);       // Normal
[[nodiscard]] Completion native_heap_refusal();              // Abort(Heap) : le répartiteur décide du rejeu

}  // namespace sshos::web::js
```

**`object.hpp` — ajouts et changements** (dans leurs blocs) :

```cpp
// FunForm : la ligne SEULE modifiée (Bound arrive à 11d, ForeignMethod en phase C).
enum class FunForm : uint8_t { Script, Intrinsic, Native };

// Fun : ajouter dans la partie publique
  // PRÉCONDITION form() == FunForm::Native : le rang de sa ligne dans kNatives.
  [[nodiscard]] uint16_t native_index() const { return natif_; }
// … un constructeur privé de plus, et le champ :
  Fun(Obj* proto, uint16_t natif)
      : Obj(CellKind::Fun, proto), form_(FunForm::Native), natif_(natif), chunk_(nullptr),
        gabarit_(0), scope_(nullptr) {}
  uint16_t natif_ = 0;
```

  (Les mutateurs d'`Obj` par lesquels un natif écrit sur une propriété EXISTANTE —
  `set_own_attributes` (11c), `set_own_value` (12a) — naissent avec leur premier appelant de
  production ; chacun appelle `Heap::note_write(this)` dès sa naissance.)

**L'époque Debug (R6), dans `value.hpp` et `heap.hpp`** — ⚠️ des membres STATIQUES (décision
contestée n° 5), constants à l'initialisation :

```cpp
// value.hpp -- dans Cell, partie privée, APRÈS next_ :
#ifndef NDEBUG
  // LE RANG D'ALLOCATION (Debug) : Heap::enfiler le pose. Une écriture sur une
  // cellule de rang < début d'instruction est une écriture sur un objet
  // PRÉEXISTANT -- celle qu'un Retry ne doit jamais suivre (R6).
  uint64_t serie_ = 0;
#endif

// heap.hpp -- partie publique de Heap :
  // L'ÉPOQUE DES ÉCRITURES SUR OBJETS PRÉEXISTANTS (Debug ; vide en Release).
  // Appelée par CHAQUE mutateur d'Obj/Arr/Args/Box (object.cpp), statique parce
  // que plusieurs n'ont pas de Heap& (remove_own, prevent_extensions, unmap).
  // La machine marque le début de chaque instruction ; l'assert de Retry de
  // dispatch() exige que l'époque n'ait pas bougé (§9.2 : « aucun effet visible »).
  static void note_write(const Cell* c) {
#ifndef NDEBUG
    if (c->serie_ < serie_debut_) ++epoque_;
#else
    (void)c;
#endif
  }
  static void mark_instruction_start() {
#ifndef NDEBUG
    serie_debut_ = serie_courante_;
#endif
  }
  [[nodiscard]] static uint64_t write_epoch() {
#ifndef NDEBUG
    return epoque_;
#else
    return 0;
#endif
  }
// … partie privée :
#ifndef NDEBUG
  static inline uint64_t serie_courante_ = 0;   // incrémentée par enfiler()
  static inline uint64_t serie_debut_ = 0;
  static inline uint64_t epoque_ = 0;
#endif
```

  (`friend class Heap` existe déjà dans `Cell` : `note_write` lit `serie_`. Les mutateurs qui
  comptent : `push_property` (donc `add_own`, `add_accessor`), `remove_own`, `prevent_extensions`,
  `Arr::put_index`, `Arr::set_length`, `Arr::remove_index`, `Args::unmap` — et ceux que les tâches
  suivantes ajoutent : `set_own_attributes`, `make_length_readonly`, `Args::unmap_key` (11c),
  `set_own_value` (12a), `Box::set_primitive_value` (14).)

**`heap.hpp`** : `[[nodiscard]] Fun* new_native(Obj* prototype, NativeId id);` — ⚠️ diverge de la
spec (`new_native(const NativeEntry*, Obj*)`) : un `NativeId` se range dans un `uint16_t` et ne
pend jamais.

**`vm.hpp` — ajouts** :

```cpp
#include "web/js/native.hpp"   // en tête, avec les autres

// partie PUBLIQUE de Vm :
  // (L'énumération `Atome` reste PRIVÉE ici : elle passe à la partie publique,
  // avec l'accesseur `atome()`, en 11c -- son premier appelant hors de la Vm.
  // `to_object_for_natives` naît aussi en 11c, avec `Object(x)`.)
  // O6 (§23.4) : livrés ICI, lus par la tâche 16.
  [[nodiscard]] const std::array<uint32_t, kNativeCount>& native_counts_for_tests() const { return natifs_; }

// partie PRIVÉE :
  // L'APPEL D'UN NATIF (§9.5), voir vm.cpp.
  // `operandes_en_place` : le receveur (s'il est une case) et les arguments sont des
  // CASES DE L'INSTRUCTION -- vrai pour `Call` et `New`, et pour `CallIntrinsic` (12a,
  // receveur hors pile MAIS arguments en place) ; faux pour un appel interne (Recu)
  // et pour un appel déplié (11d : bind, apply). ⚠️ `this_slot == kHorsPile` ne dit
  // PAS « hors place » : c'est pourquoi le paramètre est explicite.
  [[nodiscard]] Step appeler_natif(Fun* f, Value this_v, uint32_t this_slot, uint32_t argv,
                                   uint32_t argc, bool operandes_en_place, RetourVers retour,
                                   uint32_t dest);
  // Convertit l'opérande `k` (0 = receveur, 1 + i = argument i) logé dans la case
  // `slot` selon `c` -- EN PLACE, reprenable (étapes [5k, 5k+4], §9.4).
  [[nodiscard]] Step convertir_operande(uint32_t k, uint32_t slot, Coerce c, bool receveur);
  [[nodiscard]] bool installer_natifs();             // le constructeur ; faux au plafond
  static constexpr uint32_t kHorsPile = 0xFFFFFFFFu; // un receveur qui n'est pas une case
  std::array<uint32_t, kNativeCount> natifs_{};      // O6
  std::array<Obj*, kPorteurCount> porteurs_{};       // TRACÉS : où l'installateur pose
```

**Le cœur, donné EN ENTIER** (`vm.cpp`) — c'est lui qui tient le §9.5 :

```cpp
// L'APPEL D'UN NATIF (§9.5). Le receveur est dans la case `this_slot` (ou, si
// kHorsPile, la valeur `this_v`), les arguments dans [argv, argv+argc) : des
// CASES DE L'INSTRUCTION, au-dessous de sp_, si `operandes_en_place` -- sinon
// des cases de l'appelant (Recu) ou recopiées au-dessus de sp_ (dépliage, 11d).
//
// DANS CET ORDRE, et c'est l'ordre que chaque intégrée vérifie contre ES5.1 :
//  1. le contrôle de type du receveur (Verif) -- pur ;
//  2. la conversion du receveur, puis de chaque argument, EN PLACE dans sa
//     case : une conversion faite survit à un Pushed, un Retry, un Interrupted
//     (état partiel SÛR (a) du §9.2) et la réexécution la SAUTE -- une
//     primitive déjà au bon type n'est pas reconvertie ;
//  3. le natif, qui ne voit que des valeurs converties et ne peut pas appeler de JS.
// ⚠️ UN NATIF REÇOIT LE `this` BRUT : push_frame remplace un this nul par le
// global (§10.4.3, code de FONCTION) ; une intégrée ne le fait pas
// (`String.prototype.trim.call(null)` lève).
Step Vm::appeler_natif(Fun* f, Value this_v, uint32_t this_slot, uint32_t argv, uint32_t argc,
                       bool operandes_en_place, RetourVers retour, uint32_t dest) {
  const NativeEntry& e = kNatives[f->native_index()];
  const bool construit = retour == RetourVers::Construit;
  if (construit && e.construire == nullptr)
    return lever(ErrorKind::TypeError, std::u16string(e.nom) + u" n'est pas un constructeur");
  const Value self = this_slot == kHorsPile ? this_v : pile_[this_slot];
  if (!construit && e.receveur_verifie != Verif::Aucune && !verifie(self, e.receveur_verifie))
    return lever(ErrorKind::TypeError, nom_complet(e) + u" exige " + nom_de_verif(e.receveur_verifie));
  auto exige_js = [](const Value& v, Coerce c) {
    return v.is_object() && (c == Coerce::ToString || c == Coerce::ToNumber);
  };
  auto spec = [&e](uint32_t i) { return i < e.arguments.size() ? e.arguments[i] : e.reste; };
  // HORS PLACE : un APPEL INTERNE (accesseur, valueOf/toString). Le receveur est
  // une valeur, et les arguments sont des cases de l'APPELANT -- la valeur d'un
  // `o.x = v` que SetProp laisse comme résultat : les convertir sous lui
  // changerait `(o.x = 5) + ''` en silence. Ils sont RECOPIÉS au-dessus de sp_
  // (aucune collecte dans une instruction : ces cases n'ont pas à être tracées),
  // SANS toucher sp_ ni l'étape de l'appelant, et seules les conversions SANS
  // JavaScript y sont permises (convertir_sans_js : pure, rend Next, Threw ou Retry).
  // Même régime pour un appel DÉPLIÉ (11d : bind, apply) dont les opérandes ne
  // sont plus des cases de l'instruction : ses arguments sont déjà au-dessus de sp_.
  // ⚠️ PAS `this_slot == kHorsPile` : `CallIntrinsic` (12a) a un receveur hors pile
  // et des arguments EN PLACE -- `%ToString(objet)` doit y tourner du JS, par trame.
  if (!operandes_en_place && !construit) {
    bool js = !construit && exige_js(self, e.receveur);
    for (uint32_t i = 0; i < argc && !js; ++i) js = exige_js(pile_[argv + i], spec(i));
    // ⚠️ RETIRÉ PAR LA TÂCHE 11d (le tremplin, qui donne à l'appel une pile à lui) :
    // refus NOMMÉ et temporaire.
    if (js) return lever(ErrorKind::TypeError, u"conversion d'un appel interne vers un natif : arrive avec le tremplin (11d)");
    if (sp_ + 1 + argc + 64 >= kMaxStack) return echec_empile(Empile::Profondeur);
    // À REBOURS : après un bind, argv peut valoir sp_ (les cases se chevauchent).
    for (uint32_t i = argc; i-- > 0;) pile_[sp_ + 1 + i] = pile_[argv + i];
    pile_[sp_] = self;
    this_slot = sp_;
    argv = sp_ + 1;
    if (e.receveur != Coerce::None) {
      const Step st = convertir_sans_js(pile_[this_slot], e.receveur, true);
      if (st != Step::Next) return st;
    }
    for (uint32_t i = 0; i < argc; ++i) {
      if (spec(i) == Coerce::None) continue;
      const Step st = convertir_sans_js(pile_[argv + i], spec(i), false);
      if (st != Step::Next) return st;
    }
  } else {
    // EN PLACE : les cases de l'instruction (Call : [fn][this][args] ; New et
    // CallIntrinsic : [args], sans case de receveur). Dans l'ordre, chacune
    // reprenable à son étape. Un receveur HORS PILE n'est jamais converti : une
    // intrinsèque (porteur Intrinseque) a `receveur = Coerce::None`.
    assert(this_slot != kHorsPile || construit || e.receveur == Coerce::None);
    if (!construit && this_slot != kHorsPile && e.receveur != Coerce::None) {
      const Step st = convertir_operande(0, this_slot, e.receveur, true);
      if (st != Step::Next) return st;
    }
    for (uint32_t i = 0; i < argc; ++i) {
      if (spec(i) == Coerce::None) continue;
      const Step st = convertir_operande(1 + i, argv + i, spec(i), false);
      if (st != Step::Next) return st;
    }
  }
  // 3. LE NATIF. Aucune collecte ne tombe dans une instruction (§9.2) : argv
  // pointe dans pile_, taille fixe, jamais réallouée (§9.1).
  const Value recv = (this_slot == kHorsPile || construit) ? this_v : pile_[this_slot];
  ++natifs_[f->native_index()];
  const Completion c = (construit ? e.construire : e.fn)(*this, recv, &pile_[argv], argc, *interruption_);
  switch (c.kind) {
    case Completion::Kind::Normal:
      if (retour == RetourVers::Recu) {
        // UN APPEL INTERNE RENDU SANS TRAME (le précédent : entrer_eval, vm.cpp:937-944) :
        // l'appelant RÉEXÉCUTE son instruction, pc rembobiné ici, étape intacte, et lit `recu`.
        trames_.back().recu = c.value;
        trames_.back().pc = ip_;
        return Step::Returned;
      }
      pile_[dest] = c.value;
      sp_ = dest + 1;
      return Step::Next;
    case Completion::Kind::Throw:
      exception_ = c.value;
      return Step::Threw;
    case Completion::Kind::Interrupted:
      return Step::Interrupted;   // AVANT tout effet visible (Global Constraints) : rejouée en entier
    case Completion::Kind::Abort:
      return e.rejouable ? refus_du_tas() : tas_epuise();
  }
  return tas_epuise();
}
```

  `convertir_operande(k, slot, c, receveur)` : poser `etape = max(etape, 5k)` ; si
  `etape >= 5(k+1)` → `Next` (déjà fait) ; sinon selon `c` — `ToString` : receveur nul →
  `TypeError` (CheckObjectCoercible) ; argument `undefined` → laissé ; objet →
  `to_primitive(slot, true)` (rend `Pushed`/`Threw`/`Retry` tels quels) puis `en_chaine` ;
  primitive → `en_chaine` (`refus_du_tas()` au plafond). `ToNumber` : idem avec
  `to_primitive(slot, false)` puis `primitive_en_nombre`. `ToObject` : nul → `TypeError` ; primitive
  → `envelopper` (`refus_du_tas()` au plafond). Écrire le résultat dans `pile_[slot]`, puis
  `etape = 5(k+1)`. ⚠️ `to_primitive` lit son étape LOCALE par `etape % 5` et sa base par
  `etape - locale` : c'est pourquoi l'opérande k occupe exactement `[5k, 5k+4]`.
  `convertir_sans_js(Value& v, Coerce c, bool receveur)` (neuve, privée) : la même table pour une
  PRIMITIVE seulement (précondition : `exige_js` faux, tenue par un `assert` en Debug), sans étape. `verifie(v, Verif)`,
  `nom_complet(e)` (« Number.prototype.toPrecision », par `kNomsDePorteurs[e.porteur].affiche` +
  `.` + `e.nom`) et `nom_de_verif(Verif)` (« un nombre », « une chaîne »…) : fonctions de l'espace
  anonyme de `vm.cpp`.
  ⚠️ Un appel `Construit` ne convertit pas de receveur (il n'y en a pas) et le natif reçoit
  `this_v` indéfini : un constructeur natif fabrique lui-même son objet (ES5.1 : `new Number(x)` a
  pour prototype l'intrinsèque, jamais `F.prototype` lu).

**Les autres sites de `vm.cpp` :**
- `appeler()` : `case FunForm::Native: return appeler_natif(f, this_v, retour == RetourVers::Pile
  ? argv - 1 : kHorsPile, argv, argc, retour == RetourVers::Pile, retour, dest);` — ⚠️ l'invariant
  « pour `Pile`, le receveur est la case `argv - 1` » est celui de `Call` (`[fn][this][args]`,
  vm.cpp:1603-1614) ; l'écrire en commentaire.
- `op_appel()` (New, vm.cpp:1615-1630) : une `Native` passe par `appeler_natif(…, /*operandes_en_place*/
  true, RetourVers::Construit, base)` (receveur `kHorsPile`, `this_v` indéfini) ; le message
  « `eval` n'est pas un constructeur » (vm.cpp:1619) devient « … n'est pas un constructeur » nommé
  par la forme.
- `dispatch()` : en Debug, `Heap::mark_instruction_start()` avant `executer(op)`, et l'assert de
  `Retry` gagne `assert(Heap::write_epoch() == epoque_avant && "Retry après une écriture sur un
  objet préexistant")`.
- **Le constructeur** : `function_proto` devient `new_native(object_proto,
  NativeId::FunctionPrototype)` (ES5.1 §15.3.4 : « itself a Function object … returns undefined »),
  `length = 0`. Puis **`porteurs_` reçoit les objets qui existent déjà**, AVANT l'installateur :
  `porteurs_[Global] = global_`, `[ObjectProto] = object_proto`, `[FunctionProto] = function_proto`,
  `[ArrayProto] = array_proto`, `[StringProto] = string_proto`, `[NumberProto] = number_proto`,
  `[BooleanProto] = boolean_proto` (11a). ⚠️ Chaque tâche qui crée un objet porteur le range de
  même AVANT `installer_natifs()` : `Math` (11f), `Json` (13), `DateProto` (14), `Console` (15) ;
  les porteurs `…Ctor` sont remplis par l'installateur lui-même (`definit`). Puis
  `installer_natifs()` : pour chaque ligne dont le porteur n'est ni `Aucun`, ni `Special`, ni
  `Intrinseque`, créer la `Fun` (`new_native(function_proto, id)`), lui poser `length` (drapeaux
  `0`), et la poser sur `porteurs_[porteur]` sous `nom` avec `kWritable | kConfigurable` (ES5.1
  §15 : « writable, configurable, non enumerable ») — `assert(porteurs_[porteur] != nullptr)` ; si
  `definit != Aucun`, ranger la `Fun` dans `porteurs_[definit]`, et, pour la ligne de
  `kLiensDeConstructeurs` dont `ctor == definit`, poser `C.prototype = porteurs_[proto]` (drapeaux
  `0`) et `porteurs_[proto].constructor = C` (`kWritable | kConfigurable`). **Toutes les allocations
  d'abord ne s'imposent pas ici** : le constructeur n'est pas une instruction (un échec →
  `naufrage_`). Tracer `porteurs_`. (Aucun constructeur n'est installé à 11b : le cas du lien
  vit dans chaque tâche qui en livre un — `Object` 11c, `String` 11e, `Number`/`Boolean` 11f,
  `Array` 12c, `Date` 14 ; `Function`, intrinsèque, pose le sien en 11d.)

- [ ] **Step 1 : les cas** (ajoutés à `tests/test_web_js_lib.cpp`) :

```cpp
TEST(web_js_lib_function_prototype_is_a_callable_native) {
  Heap h;
  Vm vm(h);
  REQUIRE(vm.intrinsics().function_proto->cell_kind() == CellKind::Fun);
  // typeof d'un Fun natif : "function" PAR TEST DE TYPE (§6.2).
  Obj* g = vm.global();
  Str* nom = h.intern(u"fp2");
  REQUIRE(g->add_own(h, nom, Value::function(static_cast<Fun*>(vm.intrinsics().function_proto)), kDefaultData));
  CHECK_EQ(ev(vm, u"typeof fp2 + fp2() + fp2.length"), std::string("functionundefined0"));   // ES5.1 §15.3.4
  CHECK_EQ(ev(vm, u"new fp2()"), std::string("THROW"));   // pas un constructeur
}

TEST(web_js_lib_object_prototype_to_string_names_the_class) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"({}).toString()"), std::string("[object Object]"));
  CHECK_EQ(ev(vm, u"var t = ({}).toString; var a = [1]; a.t = t; a.t()"), std::string("[object Array]"));
  CHECK_EQ(ev(vm, u"var f = function(){}; f.t = t; f.t()"), std::string("[object Function]"));
  CHECK_EQ(ev(vm, u"var r; try { null.x } catch (e) { e.t = t; r = e.t() } r"), std::string("[object Error]"));
  CHECK_EQ(ev(vm, u"(function(){ arguments.t = t; return arguments.t() })()"), std::string("[object Arguments]"));
  // (Une PRIMITIVE comme receveur -- « [object String] », « [object Number] », SANS
  // Box -- exige `String.prototype`/`Number.prototype` : cas en 11e et 11f.)
  CHECK_EQ(ev(vm, u"t.length + ',' + (t.prototype === undefined) + ',' + typeof t"), std::string("0,true,function"));
  CHECK_EQ(ev(vm, u"var k = ''; for (var p in {}) k += p; k"), std::string(""));   // non énumérable
  CHECK_EQ(ev(vm, u"new t()"), std::string("THROW"));
}

TEST(web_js_lib_to_primitive_calls_a_native_to_string_without_a_frame) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'' + {}"), std::string("[object Object]"));
  CHECK_EQ(ev(vm, u"({}) + 1"), std::string("[object Object]1"));
  CHECK_EQ(ev(vm, u"var o = {}; o[{}] = 3; o['[object Object]']"), std::string("3"));   // la clé calculée
  CHECK_EQ(ev(vm, u"({}) == '[object Object]'"), std::string("true"));
}

// LE RÉPARTITEUR CONVERTIT EN PLACE ET REPREND (§9.2, §9.4) : sous torture, et
// avec un arrêt à CHAQUE consultation, la conversion d'un opérande de natif
// n'est ni perdue ni rejouée. (Object.prototype.toString n'a pas d'argument
// converti : le cas qui exerce les étapes 5k..5k+4 sur un argument vit en 11c,
// sur hasOwnProperty ; celui-ci tient la pile et l'issue Returned.)
TEST(web_js_lib_a_native_called_internally_under_torture_and_interruptions) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  int appels = 0;
  Interrupt in([&] { return (++appels % 2) == 0; });
  Completion c = vm.eval(u"var s = ''; for (var i = 0; i < 30; i++) s += {} + i; s.length", in);
  int reprises = 0;
  while (c.kind == Completion::Kind::Interrupted && reprises < 100000) {
    ++reprises;
    Interrupt suite([&] { return (++appels % 2) == 0; });
    c = vm.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(c.value.as_number(), 30.0 * 15 + 10 + 20 * 2);   // « [object Object] » = 15 unités, i : 10×1 + 20×2
  CHECK(reprises > 0);
}

#ifndef NDEBUG
// L'ÉPOQUE (R6) : une écriture sur un objet PRÉEXISTANT la fait bouger, une
// écriture sur un objet né dans l'instruction non.
TEST(web_js_lib_the_debug_write_epoch_counts_only_preexisting_objects) {
  Heap h;
  PlainObj* vieux = h.new_object(nullptr);
  Heap::mark_instruction_start();
  const uint64_t e0 = Heap::write_epoch();
  PlainObj* neuf = h.new_object(nullptr);
  REQUIRE(neuf->add_own(h, h.intern(u"a"), Value::number(1), kDefaultData));
  CHECK_EQ(Heap::write_epoch(), e0);
  REQUIRE(vieux->add_own(h, h.intern(u"b"), Value::number(1), kDefaultData));
  CHECK_EQ(Heap::write_epoch(), e0 + 1);
  vieux->prevent_extensions();
  CHECK_EQ(Heap::write_epoch(), e0 + 2);
}
#endif
```

  (Le compte du quatrième cas : `{} + i` vaut « [object Object] » (15 unités) suivi de `i` ;
  vérifier au rouge, et corriger le CHECK si l'arithmétique du plan est fausse — le dire.)
- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : implémenter.** `FunForm::Native` d'abord : constater que `Vm::appeler` ne compile
  plus (`-Wswitch -Werror`, vm.cpp:906-933) — c'est le garde du §6.2 ; puis `native.hpp`,
  `new_native`, l'époque, le répartiteur, l'installateur. `nat_object_proto_to_string` (ES5.1
  §15.2.4.2) : `undefined` → « [object Undefined] », `null` → « [object Null] », une primitive →
  sa classe SANS envelopper, un objet → « Array » (Arr), « Function » (Fun), « Arguments » (Args),
  la `BoxClass` d'une Box (« JSON » pour `Json`), sinon « Object » ; la chaîne par `new_string`
  (`native_heap_refusal()` au plafond).
- [ ] **Step 4 : Release ET Debug, plus** la campagne de torture de `test_web_js_vm.cpp`
  (`web_js_vm_runs_its_campaign_under_gc_torture`) et le banc du refus : ils passent par
  `to_primitive` vers un natif dès qu'un `{}` est converti. **Recenser** les cas de la phase A qui
  changent de résultat parce qu'`Object.prototype.toString` existe (attendu : ceux qui attendaient
  `THROW` sur `'' + {}`) — chacun réécrit avec sa raison, jamais supprimé en silence. **Et un cas
  NOMMÉ d'avance** : `web_js_vm_an_outer_variable_survives_a_tostring_planted_on_object_prototype`
  (`tests/test_web_js_vm.cpp:1180-1188`) plante `toString` sur `object_proto` par `add_own`, qui ne
  vérifie PAS l'unicité de la clé (object.cpp:104-123) : après l'installation
  d'`Object.prototype.toString`, deux clés `toString` — un résultat indéfini, pas un échec franc.
  Le RÉÉCRIRE (rupture planifiée, dite au rapport) : `Property* p =
  vm.intrinsics().object_proto->find_own(h.intern(u"toString")); REQUIRE(p != nullptr); p->value =
  Value::number(7);` — une écriture de CHAMP, licite dans un test hors instruction (la règle « jamais
  un champ » vise `natives_*.cpp`), et `set_own_value` ne naît qu'en 12a — le reste du cas inchangé
  (42, 42, 7), et son commentaire mis à jour (« la phase B a posé un `toString` ; on le remplace »).
- [ ] **Step 5 : discrimination.** (a) Dans `appeler_natif`, oublier `trames_.back().pc = ip_` sur
  `Recu` : `'' + {}` doit rougir ou planter (le pc pointe après l'instruction) — le dire. (b)
  Supprimer la ligne `NativeId::ObjectProtoToString` de `kNatives` sans toucher l'énumération : la
  compilation échoue (`static_assert`). Permuter deux lignes : idem (`natifs_bien_ranges`). (c)
  Retirer `Heap::note_write` de `push_property` : le cas d'époque rougit (Debug).
- [ ] **Step 6 : vérifications.** `grep -rn "push_frame" src/` → `vm.cpp` seul ; noms neufs
  (`native_index`, `new_native`, `Coerce`, `Verif`, `Porteur`, `NativeId`, `NativeEntry`, `kNatives`,
  `kNativeCount`, `LienDeConstructeur`, `kLiensDeConstructeurs`, `note_write`,
  `mark_instruction_start`, `write_epoch`, `native_value`, `native_heap_refusal`,
  `native_counts_for_tests`) → 0 hors de `src/web/js/` (⚠️ `set_own_value`, `set_own_attributes`,
  `atome`, `native_throw`, `to_object_for_natives` ne sont PAS de cette tâche : `grep -rn
  "set_own_value\|set_own_attributes\|native_throw\|to_object_for_natives" src/` → rien) ; commande n° 3 du
  §25.3 sur les objets (`native.cpp.o`, `natives_*.cpp.o`) ; `hermeticite.py`, `couches.py --strict`.
  **Mesurer et rapporter** le coût de construction d'une `Vm` avant/après (dix passes, min et max,
  `/proc/loadavg`, §16.2) : l'installateur en est désormais une part.
- [ ] **Step 7 : commit** — `feat(js): les natifs, convertis par le repartiteur, et l'epoque Debug du rejeu`.

---
### Task 11c : `Object` et `Object.prototype` — la structure, le gel, et l'ordre des clés

**Pourquoi ici** (§12.1, colonne C++ : « pure lecture de structure ») : et parce que le gel ferme
trois reports de la phase A — `remove_index` sous `preventExtensions`, le chemin rapide d'ajout
face au gel, et l'orpheline `prevent_extensions` (R7). `Object.create`, `defineProperty(ies)` et
`getOwnPropertyDescriptor` sont en **12b** (décision contestée n° 2).

**Files :**
- Modify : `src/web/js/object.hpp/.cpp` (`Arr::length_writable`, `make_length_readonly`,
  `despecialiser`, `Obj::own_keys_in_order`, `Obj::set_own_attributes`, `Obj::reinserer` (privée) ;
  **retirer `set_prototype`** et la mention d'orpheline de `prevent_extensions`),
  `src/web/js/native.hpp` (`native_throw`, et les natifs), `src/web/js/native.cpp` (`native_throw`),
  `src/web/js/natives_object.cpp`, `src/web/js/vm.hpp` (`Atome` publique, `atome()`,
  `to_object_for_natives`, `liaison_liee_for_natives`), `src/web/js/vm.cpp` (`ecrire`, `op_elem`,
  `remove_index` via `supprimer`, `op_for_in_prepare`)
- Test : `tests/test_web_js_lib.cpp`

**Interfaces :**
- Consumes : `NativeEntry`, `Porteur`, `kLiensDeConstructeurs`, `native_value`,
  `native_heap_refusal`, l'installateur et `porteurs_` (11b) ; `Box`, `envelopper` (11a).
- Produces — **nés ici avec leur premier appelant** (ils n'étaient pas en 11b) :
  `Obj::set_own_attributes` (appelant : `figer`), `native_throw` (appelant : `figer`),
  `Vm::to_object_for_natives` (appelant : `Object(x)`, `Object.prototype.valueOf`), l'énumération
  `Vm::Atome` PUBLIQUE et `Vm::atome()` (appelant : `Object.getOwnPropertyNames`, qui rend la clé
  virtuelle `length` par `vm.atome(Vm::kLength)`) ; et `own_keys_in_order`, `length_writable`,
  `make_length_readonly`, `despecialiser`, `liaison_liee_for_natives`, `Args::unmap_key`.

```cpp
// native.hpp -- après native_value / native_heap_refusal :
// LEVER : Throw avec l'erreur NOMMÉE, ou Abort(Heap) si elle ne s'alloue pas.
[[nodiscard]] Completion native_throw(Vm& vm, ErrorKind k, std::u16string_view message);

// vm.hpp -- partie PUBLIQUE de Vm :
  // LES NOMS QUE LA MACHINE ET LES NATIFS ÉCRIVENT, internés une fois et TRACÉS.
  // ⚠️ L'énumération PASSE de la partie privée à la partie publique (ici) : un
  // natif rend `atome(kLength)` au lieu d'interner à chaque appel. Une tâche qui
  // en ajoute un l'ajoute EN FIN, avant kAtomes, avec sa chaîne dans le tableau
  // local du constructeur.
  enum Atome : uint8_t { kLength, kPrototype, kConstructor, kMessage, kName, kValueOf,
                         kToString, kLineNumber, kUndefined, kNull, kTrue, kFalse, kObject,
                         kBoolean, kNumber, kString, kFunction, kArguments, kCallee, kEval,
                         kAtomes };
  [[nodiscard]] Str* atome(Atome a) const { return atomes_[a]; }
  // ToObject pour un natif (Object(x), Object.prototype.valueOf) : la Box, ou nullptr au plafond.
  [[nodiscard]] Box* to_object_for_natives(const Value& primitive) { return envelopper(primitive); }

// object.hpp, Obj -- partie publique :
  // LA SEULE ÉCRITURE D'UN NATIF SUR UNE PROPRIÉTÉ EXISTANTE de ses attributs
  // (Global Constraints : jamais un champ) ; `p` appartient à CET objet. Appelle
  // Heap::note_write(this) : l'époque Debug la compte (R6).
  void set_own_attributes(Property* p, uint8_t flags, Value value, Value getter, Value setter);
  // LES CLÉS PROPRES DANS L'ORDRE D'ÉNUMÉRATION (Object.keys, getOwnPropertyNames,
  // for-in) : les clés d'INDICE de props_ en ordre NUMÉRIQUE croissant, puis les
  // autres en ordre d'insertion (le comportement des navigateurs ; ES5.1 se tait,
  // §20.2). Des positions dans props_. `nb_indices` (sortie) : le nombre de clés
  // d'indice EN TÊTE du vecteur -- le POINT DE COUPURE. Les propriétés VIRTUELLES
  // (partie dense d'un Arr, `length`, indices d'une Box String) n'y sont pas :
  // l'appelant met les indices virtuels EN TÊTE, puis les `nb_indices` premières
  // positions, puis `length` (getOwnPropertyNames), puis le reste.
  [[nodiscard]] std::vector<uint32_t> own_keys_in_order(size_t& nb_indices) const;
// … partie privée :
  // Ajout INTERNE, qui IGNORE `extensible_` : re-clé d'une partie dense
  // (remove_index, despecialiser) -- la propriété existait déjà, sous une autre forme.
  [[nodiscard]] bool reinserer(Heap& h, Str* key, Value v, uint8_t flags);

// ⚠️ SUPPRIMÉE (R7) : `void set_prototype(Obj* p)`. Ni setPrototypeOf ni __proto__
// ne sont ES5.1 (§20.3) ; Object.create pose le prototype À LA CRÉATION. Sans
// appelant de production possible, elle ne peut que créer un cycle que trouver()
// et describe_exception() parcourraient sans fin.

// object.hpp, Arr -- partie publique :
  // `length` NON INSCRIPTIBLE (Object.freeze, defineProperty(a, "length",
  // {writable: false})) : ES5.1 §15.4.5.1 étape 4.b -- écrire un indice >=
  // length est REFUSÉ, et `a.length = n` aussi.
  [[nodiscard]] bool length_writable() const { return length_ecrivable_; }
  void make_length_readonly();   // compte l'époque
  // LA PARTIE DENSE [depuis, size) DEVIENT des propriétés ordinaires à clé
  // décimale, kDefaultData, SANS trou (le gel, le scellement ; defineProperty sur
  // un indice, 12b). Faux au plafond du tas ou au-delà de kMaxOwnProperties --
  // et le tableau est alors INTACT : clés et réserves AVANT la première copie,
  // exactement comme remove_index. O(size - depuis) en une instruction :
  // EXCEPTION NOMMÉE au §15.2, comme remove_index.
  [[nodiscard]] bool despecialiser(Heap& h, uint32_t depuis);
// … partie privée :
  bool length_ecrivable_ = true;
```

**Les natifs** (ajoutés en fin de `NativeId` et de `kNatives`, déclarés dans `native.hpp`,
définis dans `natives_object.cpp`). Pour chacun : l'algorithme ES5.1 cité, le receveur, les
arguments — **et l'ordre vérifié** :

| Natif | ES5.1 | Ligne |
|---|---|---|
| `Object` (porteur `Global`, `definit` `ObjectCtor`, arité 1) | §15.2.1.1, §15.2.2.1 | arg `None` : `null`/`undefined`/absent → objet neuf ; sinon ToObject (`vm.to_object_for_natives` : une Box, jamais de JS ; `nullptr` → `native_heap_refusal()`) ; `construire` identique. L'installateur pose `Object.prototype` (drapeaux 0) et `Object.prototype.constructor` (`kLiensDeConstructeurs`, 11b) |
| `Object.getPrototypeOf` (1) | §15.2.3.2 | `None`, TypeError si pas un objet |
| `Object.getOwnPropertyNames` (1) | §15.2.3.4 | `None` ; dans CET ordre (celui des navigateurs) : les indices de la partie dense (ou virtuels d'une Box String), puis les `nb_indices` premières positions d'`own_keys_in_order` (clés d'indice de `props_`, ordre numérique), puis `length` (virtuel d'un Arr ou d'une Box String : `vm.atome(Vm::kLength)`), puis les autres positions |
| `Object.keys` (1) | §15.2.3.14 | `None` ; les seules énumérables, même ordre (`length` n'y est jamais : non énumérable) |
| `Object.preventExtensions` / `seal` / `freeze` (1) | §15.2.3.10 / .8 / .9 | `None` ; voir le piège ci-dessous |
| `Object.isExtensible` / `isSealed` / `isFrozen` (1) | §15.2.3.13 / .11 / .12 | `None` ; un Arr à partie dense non vide n'est ni scellé ni gelé |
| `Object.prototype.hasOwnProperty` (1) | §15.2.4.5 | arg `ToString`, receveur `None` : ES5.1 convertit `V` (étape 1) AVANT `ToObject(this)` (étape 2) — le natif fait ToObject lui-même APRÈS, sans allouer (une chaîne répond pour `length` et ses indices) |
| `Object.prototype.isPrototypeOf` (1) | §15.2.4.6 | `None` ; `V` non objet → `false` AVANT ToObject(this) (`isPrototypeOf.call(null, 1)` → false) |
| `Object.prototype.propertyIsEnumerable` (1) | §15.2.4.7 | comme `hasOwnProperty` |
| `Object.prototype.valueOf` (0) | §15.2.4.4 | receveur `ToObject` (converti par le répartiteur) ; rend le receveur |

**Le piège du gel, donné en entier** (`natives_object.cpp`) — c'est lui qui rend R6 vérifiable :

```cpp
// GELER OU SCELLER (ES5.1 §15.2.3.8-.9). ALLOUER D'ABORD, ÉCRIRE ENSUITE (R6) :
// la partie dense d'un Arr devient des propriétés (despecialiser : TOUTES ses
// clés et ses réserves avant la première copie) ; si elle échoue, RIEN n'est
// écrit et le répartiteur rejoue l'instruction (rejouable = true). Ensuite
// seulement les drapeaux -- qui n'allouent pas.
// ⚠️ UN `arguments` LIÉ : rendre un indice non inscriptible le DÉLIE (ES5.1
// §10.6, [[DefineOwnProperty]] étape 5.b.ii) après y avoir recopié la valeur de
// la liaison -- sans quoi `Object.freeze(arguments); a = 9; arguments[0]`
// rendrait 9.
Completion figer(Vm& vm, const Value* argv, size_t argc, bool geler, Interrupt& in) {
  const Value o = argc > 0 ? argv[0] : Value();
  if (!o.is_object()) return native_throw(vm, ErrorKind::TypeError,
                                          geler ? u"Object.freeze exige un objet" : u"Object.seal exige un objet");
  Obj* x = o.as_obj();
  Heap& h = vm.heap();
  if (x->cell_kind() == CellKind::Arr) {
    Arr* a = static_cast<Arr*>(x);
    if (!a->despecialiser(h, 0)) return native_heap_refusal();   // rien d'écrit : rejoué
  }
  // Plus rien n'alloue. Une Box String : ses indices virtuels sont DÉJÀ non
  // inscriptibles et non configurables ; `length` aussi.
  for (size_t i = 0; i < x->own_count(); ++i) {
    if ((i & 1023) == 0) in.poll();   // ⚠️ on NE s'arrête PAS ici : un effet a pu avoir lieu
    Property* p = x->find_own(x->own_at(i).key);
    uint8_t f = static_cast<uint8_t>(p->flags & ~kConfigurable);
    if (geler && !(p->flags & kAccessor)) f = static_cast<uint8_t>(f & ~kWritable);
    Value v = p->value;
    if (geler && x->cell_kind() == CellKind::Args) {
      if (Property* l = vm.liaison_liee_for_natives(x, p->key)) {   // neuve, publique
        v = l->value;
        static_cast<Args*>(x)->unmap_key(p->key);                    // neuve : délier par nom
      }
    }
    x->set_own_attributes(p, f, v, p->getter, p->setter);
  }
  if (x->cell_kind() == CellKind::Arr && geler) static_cast<Arr*>(x)->make_length_readonly();
  x->prevent_extensions();
  return native_value(o);
}
```

  ⚠️ Le `in.poll()` ci-dessus ne fait que POMPER : un natif ne rend `Interrupted` qu'**avant** son
  premier effet (Global Constraints) ; la boucle des drapeaux est bornée par `kMaxOwnProperties`,
  sans allocation — c'est la même exception nommée que `despecialiser` au §15.2. (Les deux
  aides `Vm::liaison_liee_for_natives` et `Args::unmap_key` sont **neuves** : la première expose
  `Vm::liaison_liee` (vm.cpp:1019) aux natifs, la seconde délie l'indice d'une clé.)

**Les sites de `vm.cpp` :**
1. `supprimer()` → `remove_index` : `Arr::remove_index` passe par `reinserer` (plus par `add_own`)
   — l'`assert(ok)` de object.cpp:191 ne peut plus échouer sous `preventExtensions` (report de la
   phase A).
2. `ecrire()` sur un Arr : `length` non inscriptible → ignoré (non strict) ; un indice `>= length`
   quand `length` est non inscriptible → ignoré.
3. `op_elem()`, le chemin rapide d'ajout (vm.cpp:1446) : exige aussi `a->length_writable()`.
   Le chemin d'écriture DENSE (`i < dense().size()`, vm.cpp:1428) reste juste : un tableau gelé ou
   scellé n'a plus de partie dense (despecialiser), donc il n'y passe pas.
4. `op_for_in_prepare()` : les propriétés propres de chaque maillon dans `own_keys_in_order(n)`
   (son `n` sans emploi ici : `length` n'est pas énumérable, la concaténation suffit) —
   la décision contestée n° 2 (d) : for-in et `Object.keys` ont UN seul ordre.

- [ ] **Step 1 : les cas** (`tests/test_web_js_lib.cpp`) :

```cpp
TEST(web_js_object_reads_structure) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"Object.keys({b: 1, a: 2}).length"), std::string("2"));
  CHECK_EQ(ev(vm, u"var k = Object.keys({b: 1, 2: 0, a: 2, 1: 0}); k[0] + k[1] + k[2] + k[3]"), std::string("12ba"));
  CHECK_EQ(ev(vm, u"var a = []; a[5] = 1; a[2] = 1; a.x = 1; var n = Object.getOwnPropertyNames(a);"
                  u" n[0] + n[1] + n[2] + n[3]"), std::string("25lengthx"));
  CHECK_EQ(ev(vm, u"var s = ''; var o = {z: 1}; o[3] = 1; o[0] = 1; for (var p in o) s += p; s"), std::string("03z"));
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf([]) === Object.getPrototypeOf(Object.getPrototypeOf([])) ? 'x' : 'ok'"), std::string("ok"));
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf(1)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"typeof Object(1) + typeof Object(null) + typeof new Object('a')"), std::string("objectobjectobject"));
  CHECK_EQ(ev(vm, u"var o = {}; Object(o) === o"), std::string("true"));
  CHECK_EQ(ev(vm, u"({a: 1}).hasOwnProperty('a') + ',' + ({}).hasOwnProperty('toString') + ',' + 'ab'.hasOwnProperty('1')"),
           std::string("true,false,true"));
  CHECK_EQ(ev(vm, u"Object.prototype.isPrototypeOf({}) + ',' + ({}).propertyIsEnumerable('toString')"), std::string("true,false"));
  CHECK_EQ(ev(vm, u"typeof Object.setPrototypeOf"), std::string("undefined"));   // R7
  // LE LIEN CONSTRUCTEUR <-> PROTOTYPE (kLiensDeConstructeurs, 11b) : prototype non inscriptible.
  CHECK_EQ(ev(vm, u"var p = Object.prototype; Object.prototype = 1; '' + (Object.prototype === p) + (p.constructor === Object)"),
           std::string("truetrue"));
}

TEST(web_js_object_has_own_property_converts_its_argument_before_this) {
  Heap h;
  Vm vm(h);
  // ES5.1 §15.2.4.5 : ToString(V) PUIS ToObject(this). L'argument converti EN
  // PLACE, à son étape (le cas qui exerce [5k, 5k+4] sur un argument de natif).
  CHECK_EQ(ev(vm, u"var log = ''; var o = { ab: 1 };"
                  u" var r = o.hasOwnProperty({ toString: function(){ log += 't'; return 'ab' } }); r + log"),
           std::string("truet"));
}

TEST(web_js_object_a_native_setter_does_not_convert_the_assigned_value) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var o = {}; var hop = o.hasOwnProperty; 0") == "0");
  // Un mutateur NATIF posé en C++ (defineProperty arrive en 12b) : l'appel
  // interne recopie ses arguments, il ne convertit pas la case de SetProp.
  Obj* o = nullptr;
  {
    Interrupt in;
    const Completion c = vm.eval(u"o", in);
    REQUIRE(c.kind == Completion::Kind::Normal);
    o = c.value.as_obj();
  }
  Interrupt in;
  const Completion hop = vm.eval(u"hop", in);
  REQUIRE(o->add_accessor(h, h.intern(u"x"), Value(), hop.value, kConfigurable));
  CHECK_EQ(ev(vm, u"(o.x = 5) + 1"), std::string("6"));     // pas « 51 »
}

TEST(web_js_object_freeze_seal_and_prevent_extensions) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = Object.freeze({a: 1}); o.a = 2; o.b = 3; delete o.a;"
                  u" '' + o.a + o.b + Object.isFrozen(o) + Object.isSealed(o) + Object.isExtensible(o)"),
           std::string("1undefinedtruetruefalse"));
  CHECK_EQ(ev(vm, u"var s = Object.seal({a: 1}); s.a = 2; delete s.a; '' + s.a + Object.isFrozen(s)"), std::string("2false"));
  CHECK_EQ(ev(vm, u"var a = [1, 2]; Object.freeze(a); a[0] = 9; a[5] = 1; a.length = 0;"
                  u" '' + a[0] + a.length + (5 in a) + Object.isFrozen(a)"), std::string("12falsetrue"));
  CHECK_EQ(ev(vm, u"Object.isFrozen([])"), std::string("false"));
  CHECK_EQ(ev(vm, u"Object.isFrozen(Object.preventExtensions([]))"), std::string("true"));   // vide, non extensible
  CHECK_EQ(ev(vm, u"function f(a){ Object.freeze(arguments); a = 9; return arguments[0] } f(1)"), std::string("1"));
}

// LES REPORTS DE LA PHASE A (registre, « Carry to B »).
TEST(web_js_object_a_non_extensible_array_still_deletes_and_never_appends) {
  Heap h;
  Vm vm(h);
  // remove_index sous preventExtensions : l'assert(ok) d'object.cpp:191 (Debug).
  CHECK_EQ(ev(vm, u"var a = [1, 2, 3]; Object.preventExtensions(a); delete a[0];"
                  u" '' + a.length + (0 in a) + a[1] + a[2]"), std::string("3false23"));
  // Le chemin rapide d'ajout (vm.cpp:1446) n'ajoute pas à un tableau non extensible…
  CHECK_EQ(ev(vm, u"a[a.length] = 9; a.length"), std::string("3"));
  // … et une propriété creuse == size y reste ÉCRIVABLE par le chemin ordinaire.
  CHECK_EQ(ev(vm, u"var b = [1, 2, 3]; delete b[1]; Object.preventExtensions(b); b[1] = 5; b[2] = 7;"
                  u" '' + (1 in b) + b[2]"), std::string("false7"));
}

// R6, LE DISCRIMINANT DE L'ÉPOQUE : le mur balayé sur un gel. Chaque position
// du mur doit rendre le bon résultat (ou, au vrai plafond, ABORT) -- et, en
// Debug, l'assert d'époque de dispatch() garantit qu'aucun Retry ne suit une
// écriture sur le tableau (retirer la réserve de despecialiser DOIT le faire tomber).
TEST(web_js_object_a_freeze_refused_by_the_heap_replays_without_effect) {
  constexpr size_t kMarge = 2048, kBalayage = 8192, kPas = 64;
  size_t rejeux = 0;
  int faux = 0;
  for (size_t delta = 0; delta < kBalayage; delta += kPas) {
    Heap h;
    Vm vm(h);
    REQUIRE(ev(vm, u"var a = []; for (var i = 0; i < 64; i++) a[i] = i; 0") == "0");
    const size_t mur = h.live_bytes_for_tests() + kMarge + delta;
    h.set_limits_for_tests(mur, mur);
    const std::string r = ev(vm, u"Object.freeze(a); a[3] = 0; '' + Object.isFrozen(a) + a[63] + a[3] + a.length");
    if (r != "true63364" && r != "ABORT") { if (faux++ == 0) std::printf("    [gel] delta=%zu : %s\n", delta, r.c_str()); }
    rejeux += vm.retries_for_tests();
  }
  CHECK_EQ(faux, 0);
  CHECK(rejeux > 0);
}
```

- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : implémenter.** Retirer `set_prototype` (et la mention d'orpheline de
  `prevent_extensions` : son appelant est `Object.preventExtensions`/`seal`/`freeze`). Les natifs,
  `despecialiser` sur le patron de `remove_index` (object.cpp:187-212), `reinserer`,
  `own_keys_in_order`, `set_own_attributes` (avec `Heap::note_write`), `native_throw`, `atome()` et
  `to_object_for_natives` (déplacés ici de 11b : leur premier appelant est ici), les quatre sites.
- [ ] **Step 4 : Release ET Debug** (le cas du mur DOIT passer en Debug : c'est l'assert d'époque
  qui le juge) ; la campagne de torture de `test_web_js_vm.cpp`.
- [ ] **Step 5 : discrimination.** (a) Retirer `reserve_charged` de `despecialiser` : **la suite
  Debug doit rougir** sur le mur (l'assert d'époque) — c'est la preuve que R6 est vérifiable ; le
  dire au rapport avec la sortie. (b) `remove_index` par `add_own` au lieu de `reinserer` : le cas
  du tableau non extensible abandonne (Debug). (c) Retirer `a->length_writable()` du chemin
  rapide : `a[5] = 1` après gel écrit (le cas rougit). (d) Retirer le délien d'`arguments` du gel :
  `f(1)` rend 9. (e) Ne pas trier les clés d'indice : « 12ba » rougit. (f) Mettre `length` AVANT
  les clés d'indice de `props_` dans `getOwnPropertyNames` : « 25lengthx » devient « length25x ».
  (g) Ne pas poser le lien de `kLiensDeConstructeurs` : `p.constructor === Object` rend `false`.
- [ ] **Step 6 : vérifications.** `grep -rn "set_prototype" src/` → **rien** ; `grep -nE
  '(->|\.)value *=|(->|\.)flags *=|dense\(\)\[[^]]*\] *=' src/web/js/natives_*.cpp` → rien ; noms
  neufs (`length_writable`, `make_length_readonly`, `despecialiser`, `own_keys_in_order`,
  `liaison_liee_for_natives`, `unmap_key`, `set_own_attributes`, `native_throw`,
  `to_object_for_natives`, `atome`) → 0 ; ajouter `despecialiser` à la liste close du §15.2 et
  du §9.2 de la spec (exception nommée, comme `remove_index`) — **dans le même commit**.
- [ ] **Step 7 : commit** — `feat(js): Object et Object.prototype, le gel des tableaux, et un seul ordre des cles`.

---

### Task 11d : `Function` — `call`, `apply`, `bind`, `new Function`, et le tremplin

**Pourquoi** (§12.1, tableau « le RÉPARTITEUR ») : `call`, `apply`, `Function` exécutent du code et
ne sont ni des natifs ni de l'amorce ; `bind` est une **forme de cellule** (§6.2). Et c'est ici que
le répartiteur cesse de pouvoir tout faire en place : un `apply` ou un `bind` mettent les arguments
**hors** des cases de l'instruction — d'où le **tremplin**.

**Files :**
- Modify : `src/web/js/object.hpp/.cpp` (`FunForm::Bound`, `IntrinsicId` étendu, champs liés),
  `src/web/js/heap.hpp/.cpp` (`new_bound`, `detruire`/`tracer_enfants` de Bound),
  `src/web/js/opcode.hpp` (`Tremplin`, EN FIN), `src/web/js/compiler.hpp/.cpp`
  (`CompileMode::Function`, `Compiler::compile_function`), `src/web/js/ast_parser.hpp` (retirer
  la mention d'orpheline de `parse_function_parts`), `src/web/js/chunk.cpp` (désassembler
  `Tremplin`), `src/web/js/native.hpp`, `src/web/js/natives_function.cpp`, `src/web/js/vm.hpp/.cpp`
- Test : `tests/test_web_js_lib.cpp`

**Interfaces :**

```cpp
// object.hpp
enum class FunForm : uint8_t { Script, Intrinsic, Native, Bound };   // ForeignMethod : phase C
// L'ORDRE EST CELUI DU RÉPARTITEUR ; kCount pour O6 (intrinsic_counts_for_tests).
enum class IntrinsicId : uint8_t { Eval, Function, Call, Apply, kCount };
inline constexpr size_t kIntrinsicIdCount = static_cast<size_t>(IntrinsicId::kCount);

// Fun -- partie publique, ajouts :
  // PRÉCONDITION form() == FunForm::Bound. ⚠️ JAMAIS une Bound : `bind` APLATIT
  // (ES5.1 §15.3.4.5 composé avec lui-même : cible d'origine, this d'origine,
  // arguments concaténés -- et `length` identique). Sans l'aplatissement, cent
  // mille `bind` successifs feraient un appel de cent mille dépliages.
  [[nodiscard]] Fun* bound_target() const { return cible_; }
  [[nodiscard]] const Value& bound_this() const { return this_lexical_; }   // le même champ que la fléchée
  [[nodiscard]] const std::vector<Value>& bound_args() const { return args_lies_; }
// … privé :
  Fun(Obj* proto, Fun* cible, Value this_lie)
      : Obj(CellKind::Fun, proto), form_(FunForm::Bound), chunk_(nullptr), gabarit_(0),
        scope_(nullptr), this_lexical_(this_lie), cible_(cible) {}
  Fun* cible_ = nullptr;
  std::vector<Value> args_lies_;   // CHARGÉ au tas à sa capacité (new_bound), déchargé par detruire()

// heap.hpp
  // UNE FONCTION LIÉE (§6.2, §10). `argv` est recopié (chargé). nullptr au plafond.
  // ⚠️ Diverge de la spec (§10 : `new_bound(Fun*, Value, const Value*, size_t)`) :
  // le prototype en premier, comme toutes les fabriques livrées.
  [[nodiscard]] Fun* new_bound(Obj* prototype, Fun* cible, Value this_lie, const Value* argv, size_t argc);

// opcode.hpp -- EN FIN, après RenewBlockScope (la valeur des précédents ne bouge
// pas), et le static_assert de la DERNIÈRE ligne passe à Tremplin :
//   Tremplin (aucun opérande). Pile de SA trame : this a1…an -> r.
//   « Appelle trames_.back().callee avec le receveur dans la case base_pile et
//   les arguments au-dessus » -- puis `Return`. Le seul code du Chunk tremplin_.

// compiler.hpp
enum class CompileMode : uint8_t {
  Program, Eval,
  Function,   // `new Function(p…, corps)` : gabarit [1] = la fonction, gabarit [0] = un programme vide
};
// Compiler -- ajout :
  // LE CONSTRUCTEUR Function (ES5.1 §15.3.2.1). `params` : les paramètres joints
  // par des virgules ; `corps` : le corps, où un `}` est une erreur et jamais la
  // fin. Premier appelant de production d'AstParser::parse_function_parts
  // (orpheline de la phase A). Même contrat que compile() (Chunk* nu : §9.2).
  [[nodiscard]] static Chunk* compile_function(Heap& h, std::u16string_view params,
                                               std::u16string_view corps, Interrupt& in,
                                               CompileError& err);

// vm.hpp -- public :
  [[nodiscard]] const std::array<uint32_t, kIntrinsicIdCount>& intrinsic_counts_for_tests() const { return intrinseques_; }
// … privé :
  // ⚠️ NON MESURÉE (§16.1). Au-delà : RangeError « pile d'exécution épuisée ».
  // Une chaîne `apply` qui se contient elle-même ([A, a] avec a[1] = a) dépilerait
  // sans fin DANS une instruction (cas ci-dessous).
  static constexpr uint32_t kMaxDepliage = 1024;
  // ⚠️ NON MESURÉE. Les arguments d'un `apply` au-delà : RangeError.
  static constexpr uint32_t kMaxArgumentsApply = kMaxStack / 4;
  // LE TREMPLIN : une trame à soi pour un appel dont les opérandes ne sont plus
  // des cases de l'instruction. Pousse [this, args] au-dessus de sp_, dans SA
  // trame (callee = f, chunk = tremplin_). Rend Pushed (Recu) ou Next.
  [[nodiscard]] Step pousser_tremplin(Fun* f, Value this_v, uint32_t argv, uint32_t argc,
                                      RetourVers retour, uint32_t dest);
  [[nodiscard]] Step construire_fonction(uint32_t argv, uint32_t argc, bool en_place,
                                         RetourVers retour, uint32_t dest);
  Chunk* tremplin_ = nullptr;        // [Tremplin][Return] -- TRACÉ
  std::array<uint32_t, kIntrinsicIdCount> intrinseques_{};
```

**Le dépliage, donné en entier** (`Vm::appeler`, qui devient une **boucle bornée**). Il remplace
le corps livré (vm.cpp:906-933) :

```cpp
// TOUT APPEL D'UN Fun (§9.4, §12.1). UNE BOUCLE BORNÉE, jamais une récursion :
// `call` relit les MÊMES cases (le receveur devient le 1er argument), `bind` et
// `apply` posent leurs arguments AU-DESSUS de sp_ -- sans rien toucher au-dessous :
// un Retry rejoue l'instruction intacte (§9.2), et l'opérande `argc` de Call,
// figé dans le bytecode, désigne toujours les mêmes cases.
// `en_place` : le receveur (case this_slot) et les arguments sont des cases de
// l'instruction -- les conversions d'un natif s'y font EN PLACE. Faux dès qu'un
// `bind` ou un `apply` a recopié : une conversion qui exige du JS passe alors
// par le TREMPLIN.
Step Vm::appeler(Fun* f, Value this_v, uint32_t argv, uint32_t argc, RetourVers retour, uint32_t dest) {
  uint32_t this_slot = retour == RetourVers::Pile ? argv - 1 : kHorsPile;   // Call : [fn][this][args]
  bool en_place = retour == RetourVers::Pile;
  for (uint32_t tours = 0;; ++tours) {
    if (tours > kMaxDepliage) return lever(ErrorKind::RangeError, u"pile d'exécution épuisée (dépliage d'appels)");
    switch (f->form()) {
      case FunForm::Script: {
        const Empile e = push_frame(f, this_slot == kHorsPile ? this_v : pile_[this_slot], argv, argc, retour, dest);
        if (e != Empile::Ok) return echec_empile(e);
        return retour == RetourVers::Recu ? Step::Pushed : Step::Next;
      }
      case FunForm::Native: {
        // ⚠️ LE RECEVEUR : après un `apply` (ou un `call` d'appel interne), this_slot
        // désigne la case du nouveau receveur et `this_v` est encore l'ANCIENNE valeur
        // (la cible de `apply`) -- c'est la valeur de la case qu'on passe, partout.
        const Value recv = this_slot == kHorsPile ? this_v : pile_[this_slot];
        if (!en_place && retour != RetourVers::Recu && exige_js_pour(f, kHorsPile, recv, argv, argc))
          return pousser_tremplin(f, recv, argv, argc, retour, dest);
        if (retour == RetourVers::Recu && exige_js_pour(f, kHorsPile, recv, argv, argc))
          return pousser_tremplin(f, recv, argv, argc, retour, dest);
        return appeler_natif(f, recv, en_place ? this_slot : kHorsPile, argv, argc, en_place, retour, dest);
      }
      case FunForm::Bound: {
        // [B…][a…] AU-DESSUS de sp_. ⚠️ Les a… peuvent déjà être au-dessus (un
        // bind atteint après un apply) : recopier À REBOURS, comme memmove.
        const std::vector<Value>& b = f->bound_args();
        const uint32_t k = static_cast<uint32_t>(b.size());
        if (static_cast<size_t>(sp_) + k + argc + 64 >= kMaxStack) return echec_empile(Empile::Profondeur);
        for (uint32_t i = argc; i-- > 0;) pile_[sp_ + k + i] = pile_[argv + i];
        for (uint32_t i = 0; i < k; ++i) pile_[sp_ + i] = b[i];
        this_v = f->bound_this();
        this_slot = kHorsPile;
        argv = sp_;
        argc += k;
        en_place = false;
        f = f->bound_target();   // jamais une Bound (aplatie)
        continue;
      }
      case FunForm::Intrinsic:
        ++intrinseques_[static_cast<size_t>(f->intrinsic())];
        switch (f->intrinsic()) {
          case IntrinsicId::Eval: return entrer_eval(argv, argc, false, retour, dest);
          case IntrinsicId::Function: return construire_fonction(argv, argc, en_place, retour, dest);
          case IntrinsicId::Call: {
            const Value cible = this_slot == kHorsPile ? this_v : pile_[this_slot];
            if (!est_fonction(cible)) return lever(ErrorKind::TypeError, u"Function.prototype.call : le receveur n'est pas une fonction");
            f = static_cast<Fun*>(cible.as_obj());
            // Le 1er argument devient le receveur : LA MÊME case -- rien ne bouge.
            if (argc > 0) { this_slot = argv; ++argv; --argc; }
            else { this_slot = kHorsPile; this_v = Value(); }
            continue;
          }
          case IntrinsicId::Apply: {
            const Value cible = this_slot == kHorsPile ? this_v : pile_[this_slot];
            if (!est_fonction(cible)) return lever(ErrorKind::TypeError, u"Function.prototype.apply : le receveur n'est pas une fonction");
            const Value tab = argc > 1 ? pile_[argv + 1] : Value();
            f = static_cast<Fun*>(cible.as_obj());
            if (argc > 0) this_slot = argv; else { this_slot = kHorsPile; this_v = Value(); }
            if (tab.is_nullish()) { argc = 0; continue; }
            if (!tab.is_object()) return lever(ErrorKind::TypeError, u"Function.prototype.apply : le second argument n'est pas un objet");
            // LE CHEMIN EN DONNÉES : length et indices lus SANS JS (un Arr, un
            // `arguments`, un objet dont `length` et les indices sont des données
            // primitives). Les éléments AU-DESSUS de sp_.
            uint32_t n = 0;
            const Lecture l = lire_tableau_en_donnees(tab.as_obj(), sp_, kMaxArgumentsApply, n);
            if (l == Lecture::TropLong) return lever(ErrorKind::RangeError, u"Function.prototype.apply : trop d'arguments");
            if (l == Lecture::ExigeJs) {
              // ⚠️ RETIRÉ PAR LA TÂCHE 12b (l'aide de l'amorce %ArrayLikeToDense, enregistrée
              // par %RegisterHelper, appelée par appel_interne quand `tab` est une case de
              // l'instruction, par le tremplin sinon) : refus NOMMÉ et temporaire.
              return lever(ErrorKind::TypeError, u"Function.prototype.apply sur un objet à accesseurs : arrive avec l'amorce (12b)");
            }
            if (l == Lecture::Tas) return refus_du_tas();
            argv = sp_;
            argc = n;
            en_place = false;
            continue;
          }
          case IntrinsicId::kCount: break;
        }
        break;
    }
    assert(false && "forme de fonction inconnue");
    return tas_epuise();
  }
}
```

  `exige_js_pour(f, this_slot, this_v, argv, argc)` (neuve, privée) : vrai si la ligne native de `f`
  demande `ToString`/`ToNumber` sur un receveur ou un argument qui est un OBJET. `lire_tableau_en_donnees`
  (neuve, privée) : `enum class Lecture : uint8_t { Ok, ExigeJs, TropLong, Tas }` ; un `Arr` →
  `length` puis chaque indice (partie dense, propriété propre de DONNÉES, ou trou : chercher sur la
  chaîne — un accesseur trouvé → `ExigeJs`) ; tout autre objet → `length` propre ou hérité de
  DONNÉES (un accesseur, ou un objet → `ExigeJs` ; une primitive → ToUint32 pur), puis chaque
  indice de même. Fabriquer la clé d'un indice alloue : `Tas` au plafond. ⚠️ ES5.1 §15.3.4.3
  étapes 5-7 : `ToUint32(length)` — `{length: -1}` vaut 2³²−1 → `TropLong`.

  **Le tremplin** : `pousser_tremplin` vérifie la profondeur (`trames_.size() >= kMaxStack / 2`
  ou `sp_ + 1 + argc + 64 >= kMaxStack` → `echec_empile(Profondeur)`), puis — et plus rien n'échoue
  — recopie `[this, a0…]` à partir de `sp_` (**à rebours** si `argv >= sp_`), pousse
  `Frame{chunk = tremplin_, pc = 0, env = env_global_, env_variables = env_global_, this_v, callee
  = f, retour, dest, base_pile = ancien sp_, base_gestionnaires}`, pose `sp_ = base + 1 + argc`, et
  rend `Pushed` (Recu) ou `Next`. `Op::Tremplin` : `const uint32_t b = trames_.back().base_pile;
  return appeler(trames_.back().callee, pile_[b], b + 1, sp_ - b - 1, RetourVers::Pile, b);` — ses
  opérandes SONT des cases de son instruction : tout s'y fait en place, et la trame rend par
  `Return`. ⚠️ Un `new` déplié (`new (String.bind(null))(o)`) : la trame tremplin porte
  `RetourVers::Construit` ; `Op::Tremplin` le lit et appelle alors `appeler(…, RetourVers::Construit,
  b)` sans receveur — sinon le [[Construct]] se perdrait en [[Call]]. Un cas :
  `typeof new (String.bind(null))({ toString: function(){ return 'x' } })` → `"object"`. `tremplin_` est un Chunk de deux octets construit par `new_chunk` dans le constructeur
  (`gabarits[0].entree = 0`).

  Le refus temporaire de 11b (« … arrive avec le tremplin (11d) ») **disparaît** : un appel interne
  vers un natif qui exige du JS passe par `pousser_tremplin(…, RetourVers::Recu, …)`.

**`new`** (`op_appel`, branche `New`) : une `Bound` se déplie (même boucle, `RetourVers::Construit`,
receveur sans objet) ; une `Native` sans `construire`, une `Intrinsic` autre que `Function`, une
fléchée → `TypeError` « … n'est pas un constructeur ». **`InstanceOf`** (vm.cpp:1943) : une `Bound`
interroge sa cible (ES5.1 §15.3.4.5.3).

**Les natifs** : `Function.prototype.bind` (Verif `Fonction`, arité 1 ; ES5.1 §15.3.4.5 : `length`
= max(0, longueur de la cible − nombre d'arguments liés), lue comme propriété propre de données —
non configurable, §12.9 ; **pas** de `prototype` ; les accesseurs empoisonnés `caller`/`arguments`
des étapes 20-21 ne sont PAS posés : c'est du mode strict, §5.3 — le dire au §20) ;
`Function.prototype.toString` (Verif `Fonction`, arité 0 ; §20.2 : texte de remplacement —
script : `function NOM() { [code source non conservé] }`, natif, intrinsèque, liée :
`function NOM() { [native code] }` — l'idiome `/\[native code\]/.test(f)` des bibliothèques
détecte ainsi les intégrées et pas les fonctions de script). Les intrinsèques `call` (arité 1) et
`apply` (arité 2) posées sur `Function.prototype`, `Function` (arité 1) sur le global avec
`prototype` = `Function.prototype` (drapeaux `0`, ES5.1 §15.3.3.1), et
`Function.prototype.constructor` = `Function`.

**`construire_fonction`** : chaque argument en `ToString` — en place, à son étape, si `en_place` ;
sinon, et s'il en faut du JS, par le tremplin ; puis `params` = les n−1 premiers joints par `,`,
`corps` = le dernier ; `compile_function` ; erreur → `SyntaxError` rattrapable, interrompue →
`Interrupted` (l'instruction se rejoue, la compilation n'a aucun effet), tas → `refus_du_tas()` ;
puis `creer_fonction(c, 1, env_lexical_, Value())` — la portée **globale** (ES5.1 §15.3.2.1 étape
11 ; §20.3). La compilation en mode `Function` : `AstParser(corps).parse_function_parts(params, …)`,
puis la descente émet un programme `End` et met le nœud racine en file : il devient le gabarit 1.

- [ ] **Step 1 : les cas** (`tests/test_web_js_lib.cpp`) :

```cpp
TEST(web_js_function_call_and_apply_rebind_this) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(a, b){ return this.x + a + b } f.call({x: 1}, 2, 3)"), std::string("6"));
  CHECK_EQ(ev(vm, u"var x = 10; function g(){ return this.x } g.call(null)"), std::string("10"));   // script : nul -> global
  CHECK_EQ(ev(vm, u"Object.prototype.toString.call(null) + Object.prototype.toString.call()"),
           std::string("[object Null][object Undefined]"));                                        // natif : this BRUT
  CHECK_EQ(ev(vm, u"f.apply({x: 1}, [2, 3])"), std::string("6"));
  CHECK_EQ(ev(vm, u"f.apply({x: 1}, {length: 2, 0: 2, 1: 3})"), std::string("6"));
  CHECK_EQ(ev(vm, u"function h(){ return f.apply({x: 0}, arguments) } h(1, 2)"), std::string("3"));
  CHECK_EQ(ev(vm, u"f.apply(null, 1)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Function.prototype.call.call(f, {x: 4}, 5, 6)"), std::string("15"));
  CHECK_EQ(ev(vm, u"Function.prototype.apply.call(f, {x: 4}, [5, 6])"), std::string("15"));
  CHECK_EQ(ev(vm, u"f.apply({x: 1}, {length: -1})"), std::string("THROW"));   // ToUint32 : 2^32-1
  // UN NATIF atteint par `apply` : le receveur est le 1er argument, PAS la cible d'apply.
  CHECK_EQ(ev(vm, u"Object.prototype.toString.apply([])"), std::string("[object Array]"));
  CHECK_EQ(ev(vm, u"'' + ({}).hasOwnProperty.apply({ab: 1}, ['ab'])"), std::string("true"));
}

TEST(web_js_function_bind_flattens_and_constructs) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(a, b){ return this.x + a + b } var b = f.bind({x: 1}, 2); '' + b(3) + b.length"), std::string("61"));
  CHECK_EQ(ev(vm, u"var bb = f.bind({x: 1}, 2).bind({x: 100}, 3); '' + bb() + bb.length"), std::string("60"));   // le this d'ORIGINE
  CHECK_EQ(ev(vm, u"var P = function(a, b){ this.s = a + b }; var B = P.bind(null, 1); var o = new B(2);"
                  u" '' + o.s + (o instanceof P) + (o instanceof B) + ('prototype' in B)"), std::string("3truetruefalse"));
  // AUCUNE RÉCURSION C++ : cent mille bind successifs (Debug + ASan compris).
  CHECK_EQ(ev(vm, u"var g = function(){ return 7 }; for (var i = 0; i < 100000; i++) g = g.bind(null); g()"), std::string("7"));
}

TEST(web_js_function_constructor_compiles_in_the_global_scope) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"new Function('a', 'b', 'return a + b')(1, 2)"), std::string("3"));
  CHECK_EQ(ev(vm, u"Function('a,b', 'return b')(1, 2)"), std::string("2"));
  CHECK_EQ(ev(vm, u"Function('return this')() === this"), std::string("true"));
  CHECK_EQ(ev(vm, u"var z = 1; function m(){ var z = 2; return Function('return z')() } m()"), std::string("1"));
  CHECK_EQ(ev(vm, u"Function({ toString: function(){ return 'return 5' } })()"), std::string("5"));
  CHECK_EQ(ev_err(vm, u"Function('}')").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(ev(vm, u"typeof Function.prototype + (Function.prototype.constructor === Function)"), std::string("functiontrue"));
}

TEST(web_js_function_to_string_says_native_code_only_for_natives) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"Object.prototype.toString.toString()"), std::string("function toString() { [native code] }"));
  CHECK_EQ(ev(vm, u"Function.prototype.call.toString()"), std::string("function call() { [native code] }"));
  CHECK_EQ(ev(vm, u"(function f(a){ return a }).toString()"), std::string("function f() { [code source non conservé] }"));
  CHECK_EQ(ev(vm, u"Function.prototype.toString.call({})"), std::string("THROW"));   // Verif::Fonction
}

// LE TREMPLIN : un appel déplié (bind) vers un natif dont l'argument exige du JS.
TEST(web_js_function_the_trampoline_converts_outside_the_instruction) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = ''; var hop = Object.prototype.hasOwnProperty.bind({ab: 1});"
                  u" hop({ toString: function(){ log += 't'; return 'ab' } }) + log"), std::string("truet"));
  CHECK_EQ(ev(vm, u"Object.prototype.hasOwnProperty.apply({ab: 1}, [{ toString: function(){ return 'ab' } }])"), std::string("true"));
}

TEST(web_js_function_a_self_containing_apply_chain_is_a_named_range_error) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"var A = Function.prototype.apply; var a = []; a[0] = A; a[1] = a; A.apply(A, a)")
               .rfind("RangeError", 0), 0u);
}

TEST(web_js_function_calls_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(a, b){ return [this.x, a, b].length + a } var s = 0;"
                  u" for (var i = 0; i < 20; i++) s += f.call({x: [i]}, i, 0) + f.apply(null, [1, [2]]) + f.bind({}, 2)(3);"
                  u" s"), std::string("430"));
  CHECK(h.collections_for_tests() > 100);
}
```

  (Le dernier : par tour `3 + i`, puis `4` (`this` global, `a` = 1), puis `5` → Σ (12 + i) pour
  i < 20 = 240 + 190 = 430 ; **corriger le CHECK au rouge** si le plan s'est trompé — le dire.)
- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : implémenter.** `FunForm::Bound` et `IntrinsicId` étendus d'abord : constater que
  `appeler` (switch exhaustif) et `heap.cpp` refusent de compiler ; `Op::Tremplin` : constater que
  `executer` et `disassemble_for_tests` refusent aussi.
- [ ] **Step 4 : Release ET Debug, et la torture.**
- [ ] **Step 5 : discrimination.** (a) Recopier les arguments d'un `bind` DANS les cases de
  l'instruction (sous `sp_`) au lieu d'au-dessus : sous le mur balayé de 11c étendu à `hop(…)`, un
  Retry doit rendre un résultat faux — sinon le dire (la sonde serait aveugle). (b) Ne pas aplatir
  `bind` : le cas de cent mille `bind` déborde la pile C++ ou dépasse `kMaxDepliage` — le dire. (c)
  Retirer la borne `kMaxDepliage` : le cas de la chaîne qui se contient elle-même dépasse son délai
  — interrompre au bout de 10 s, le dire. (d) Retirer le tremplin (appeler `appeler_natif` hors
  place) : le cas `hop(…)` lève ou rend faux. (e) Passer `this_v` au lieu de
  `recv` (`this_slot == kHorsPile ? this_v : pile_[this_slot]`) à `appeler_natif` : les deux CHECK
  « natif atteint par `apply` » rougissent (`[object Function]`, `false`).
- [ ] **Step 6 : vérifications.** Commande n° 5 du §25.3 : `grep -rn "push_frame" src/` → vm.cpp
  seul ; `grep -n "parse_function_parts" src/` → un appelant de production (compiler.cpp) ; noms
  neufs (`bound_target`, `bound_this`, `bound_args`, `new_bound`, `compile_function`, `Tremplin`,
  `kIntrinsicIdCount`, `intrinsic_counts_for_tests`) → 0.
- [ ] **Step 7 : commit** — `feat(js): call, apply, bind et new Function au repartiteur, et le tremplin`.

---
### Task 11e : `String` et `String.prototype` (colonne C++)

**Pourquoi** (§12.1 : « pure manipulation de `Str` ») ; et les deux entrées n° 1 et n° 5 de la
Review Focus vivent ici. **Hors de cette tâche** : `split` et `replace` (12b, habillages JS —
décision contestée n° 2) ; `match`, `search` et toute forme à MOTIF (satellite : refus nommé).

**Files :** Create `src/web/js/natives_string.cpp`, `tests/test_web_js_string.cpp` (avec les cas
DÉPLACÉS de 11a et 11b qui lisent `String.prototype`) ; Modify `src/web/js/native.hpp`,
`src/web/js/vm.cpp` (l'installateur pose `String`, `fromCharCode`).

**Les natifs.** Receveur `ToString` (avec CheckObjectCoercible) sauf mention ; « undefined
laissé » est la règle de `Coerce` (native.hpp) : le natif applique la norme.

| Natif (arité) | ES5.1 | Arguments, et la règle qui mord |
|---|---|---|
| `String` (1), porteur `Global`, `definit` `StringCtor` | §15.5.1.1, §15.5.2.1 | arg `ToString` ; **`String()` → `""` mais `String(undefined)` → `"undefined"`** : `argc` décide ; `construire` → Box String (`new String`) |
| `String.fromCharCode` (1) | §15.5.3.2 | reste `ToNumber` ; ToUint16 de chacun (`65536 + 65` → `"A"`) |
| `toString`, `valueOf` (0) | §15.5.4.2-.3 | receveur `None`, **Verif `Chaine`** (non génériques) |
| `charAt`, `charCodeAt` (1) | §15.5.4.4-.5 | `ToNumber` ; undefined → 0 ; hors bornes → `""` / `NaN` |
| `concat` (1) | §15.5.4.6 | reste `ToString` ; `Str::kMaxLength` → RangeError |
| `indexOf` (1), `lastIndexOf` (1) | §15.5.4.7-.8 | `ToString`, `ToNumber` ; `indexOf(undefined)` cherche `"undefined"` ; `lastIndexOf` : position NaN → +∞ ; **`in.poll()` toutes les 1 024 positions** |
| `localeCompare` (1) | §15.5.4.9 | `ToString` ; ordre des unités (la norme le laisse à l'implémentation : pas un écart) |
| `slice` (2), `substring` (2), `substr` (2, annexe B.2.3) | §15.5.4.13, .15, B.2.3 | `ToNumber` ; **undefined = la longueur (fin) / +∞ (substr)** |
| `toLowerCase`, `toUpperCase` (0), `toLocaleLowerCase`, `toLocaleUpperCase` (0) | §15.5.4.16-.19 | `casse.hpp` ; `TropLongue` → RangeError, `Interrompu` → Interrupted ; les `Locale` sont des ALIAS (§20.1 n° 3) |
| `trim` (0) | §15.5.4.20 | `est_blanc` (number.hpp) |
| `match`, `search` (1) | §15.5.4.10, .12 | **refus NOMMÉ TEMPORAIRE** (« ⚠️ RETIRÉ PAR R5 (satellite) », à écrire en commentaire au-dessus des deux natifs) : `TypeError` « String.prototype.match arrive avec le satellite RegExp » — ES5.1 fait TOUJOURS d'un argument un motif (`new RegExp(x)`), il n'existe pas de forme à chaîne. **Sans cas** (Global Constraints : un refus temporaire n'a pas de cas ; R5 porte le cas du comportement réel) |

  Toute nouvelle chaîne par `new_string` ; au plafond `native_heap_refusal()` (aucune écriture :
  rejouable).

- [ ] **Step 1 : les cas** (`tests/test_web_js_string.cpp` ; même en-tête que `test_web_js_lib.cpp`) :

```cpp
TEST(web_js_string_methods_follow_es51) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'abcabc'.indexOf('c') + ',' + 'abcabc'.lastIndexOf('c') + ',' + 'abc'.indexOf('c', 5)"), std::string("2,5,-1"));
  CHECK_EQ(ev(vm, u"'undefined'.indexOf() + ',' + 'abc'.lastIndexOf('a', NaN)"), std::string("0,0"));
  CHECK_EQ(ev(vm, u"'abc'.slice(1) + 'abc'.slice(0, NaN) + '|' + 'abc'.slice(-2) + 'abc'.substring(2, 0) + 'abcd'.substr(1, 2) + 'abc'.substr(-1)"),
           std::string("bc|bcabbcc"));
  CHECK_EQ(ev(vm, u"'abc'.charAt(1) + 'abc'.charCodeAt(0) + '[' + 'abc'.charAt(9) + ']'"), std::string("b97[]"));
  CHECK_EQ(ev(vm, u"String.fromCharCode(65, 66.7, 65536 + 67)"), std::string("ABC"));
  CHECK_EQ(ev(vm, u"String() + '|' + String(undefined) + '|' + String(null) + '|' + String(12)"), std::string("|undefined|null|12"));
  CHECK_EQ(ev(vm, u"typeof new String('a') + new String('ab').length + (new String('a') == 'a')"), std::string("object2true"));
  CHECK_EQ(ev(vm, u"'  \\u00A0x y\\uFEFF\\n'.trim()"), std::string("x y"));
  // Le reste `ToString` sur un OBJET (par le répartiteur ; `[2]` attendrait Array.prototype.toString, 12c).
  CHECK_EQ(ev(vm, u"'a'.concat(1, null, { toString: function(){ return '2' } })"), std::string("a1null2"));
  CHECK_EQ(ev(vm, u"String.prototype.toString.call({})"), std::string("THROW"));   // non générique
  CHECK_EQ(ev(vm, u"String.prototype.trim.call(null)"), std::string("THROW"));     // CheckObjectCoercible
  CHECK_EQ(ev(vm, u"String.prototype.trim.call(12)"), std::string("12"));
  CHECK_EQ(ev(vm, u"'a'.localeCompare('b') < 0"), std::string("true"));
  // LE LIEN CONSTRUCTEUR <-> PROTOTYPE (kLiensDeConstructeurs, 11b).
  CHECK_EQ(ev(vm, u"var p = String.prototype; String.prototype = 1; '' + (String.prototype === p) + (p.constructor === String)"),
           std::string("truetrue"));
}

TEST(web_js_string_case_conversion_is_unicode) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'straße'.toUpperCase()"), std::string("STRASSE"));
  CHECK_EQ(ev(vm, u"'\\u0130'.toLowerCase().length"), std::string("2"));
  CHECK_EQ(ev(vm, u"'ÉTÉ'.toLocaleLowerCase()"), std::string("été"));
  CHECK_EQ(ev(vm, u"'\\u0391\\u03A3'.toLowerCase() === '\\u03B1\\u03C3'"), std::string("true"));   // §20.1 n° 3
}

// REVIEW FOCUS N° 1 : le receveur converti PAR LE RÉPARTITEUR (§9.4), avant
// l'argument, une fois chacun, à travers `call` -- sans une trame C++ de plus.
TEST(web_js_string_the_dispatcher_converts_this_then_the_argument_once_each) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = ''; var r = String.prototype.indexOf.call("
                  u"{ toString: function(){ log += 't'; return 'abc' } },"
                  u" { toString: function(){ log += 'a'; return 'b' } }); r + log"), std::string("1ta"));
  // Sous torture, et avec un arrêt à chaque consultation : ni perdu, ni rejoué.
  Heap h2;
  h2.set_gc_stress_for_tests(true);
  Vm vm2(h2);
  int appels = 0;
  Interrupt in([&] { return (++appels % 2) == 0; });
  Completion c = vm2.eval(u"var log = ''; for (var i = 0; i < 10; i++) String.prototype.indexOf.call("
                          u"{ toString: function(){ log += 't'; return 'abc' } }, { toString: function(){ log += 'a'; return 'b' } });"
                          u" log", in);
  for (int k = 0; c.kind == Completion::Kind::Interrupted && k < 100000; ++k) {
    Interrupt suite([&] { return (++appels % 2) == 0; });
    c = vm2.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(jstest::texte(c.value), std::string("tatatatatatatatatata"));
}

// REVIEW FOCUS N° 5 : un natif interrompu EN BOUCLE rend la main, et la reprise
// rend le bon résultat. 2^23 = Str::kMaxLength unités, un `Stop` qui tombe
// pendant le parcours (la 2e consultation : ~512 polls, alors que la machine
// n'a fait que quelques instructions -- et le natif en fait 8 192).
TEST(web_js_string_index_of_on_8_mi_units_yields_to_a_stop) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var s = 'a'; while (s.length < 8388608) s += s; s.length") == "8388608");
  int appels = 0;
  Interrupt in([&] { return ++appels == 2; });
  const Completion c = vm.eval(u"s.indexOf('b')", in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  CHECK(appels >= 2);
  Interrupt suite;
  const Completion d = vm.resume(suite);
  REQUIRE(d.kind == Completion::Kind::Normal);
  CHECK_EQ(d.value.as_number(), -1.0);
}

TEST(web_js_string_natives_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var r = ''; for (var i = 0; i < 20; i++) r += ('x' + i).toUpperCase().slice(0, 1) + 'ab'.charAt(i % 2); r.length"),
           std::string("40"));
}

// --- DÉPLACÉS DE 11a ET 11b : ils lisent `String.prototype`, qui n'existe comme
// EXPRESSION qu'ici. Le code qu'ils exercent (lire, trouver, ecrire, supprimer,
// for-in d'une Box String, push_frame ; Object.prototype.toString d'une
// primitive) est livré par 11a et 11b. ---

TEST(web_js_string_a_primitive_finds_its_own_prototype_without_a_wrapper) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"String.prototype.f = function(){ return 'S' + this.length }; 'abc'.f()"), std::string("S3"));
}

TEST(web_js_string_a_non_strict_function_sees_a_boxed_this) {
  Heap h;
  Vm vm(h);
  // ES5.1 §10.4.3 étape 3 : ToObject(this) pour du code NON strict (§5.3 : tout l'est).
  CHECK_EQ(ev(vm, u"String.prototype.t = function(){ return typeof this }; 'a'.t()"), std::string("object"));
  CHECK_EQ(ev(vm, u"String.prototype.u = () => typeof this; 'a'.u()"), std::string("object"));   // le this LEXICAL : le global
}

TEST(web_js_string_a_string_box_has_virtual_read_only_indices_and_length) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"String.prototype.self = function(){ return this }; var b = 'xy'.self();"
                  u" var r = typeof b; r += b.length; r += b[1]; b[1] = 'z'; r += b[1];"
                  u" r += delete b[0]; r += delete b.length; b.length = 9; r += b.length;"
                  u" var k = ''; for (var p in b) k += p; r + k"),
           std::string("object2yyfalsefalse201self"));
  CHECK_EQ(ev(vm, u"var c = 'ab'.self(); ('1' in c) + ',' + ('2' in c) + ',' + ('length' in c)"),
           std::string("true,false,true"));
}

TEST(web_js_string_object_prototype_to_string_of_a_primitive_does_not_box) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var t = ({}).toString; String.prototype.t = t; 'x'.t()"), std::string("[object String]"));
}

TEST(web_js_string_a_string_box_survives_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"String.prototype.self = function(){ return this }; var s = 0;"
                  u" for (var i = 0; i < 40; i++) { var b = ('a' + i).self(); s += b.length + (b[0] === 'a' ? 1 : 0) }"
                  u" var r; with ('xyz') { r = length } s + r"), std::string("153"));
  CHECK(h.collections_for_tests() > 100);
}
```

  (Somme du dernier cas : `('a'+i).length` vaut 2 pour i < 10 et 3 sinon : 10×3 + 30×4 = 150,
  plus `r` = 3 — `s` et `r` sont deux NOMBRES : `s + r` vaut **153**, pas « 1513 ». Vérifier
  l'arithmétique au rouge.)

- [ ] **Step 2 : rouge.** **Step 3 : implémenter.** **Step 4 : Release ET Debug.**
- [ ] **Step 5 : discrimination.** (a) Convertir l'argument AVANT le receveur dans
  `appeler_natif` : « 1ta » devient « 1at ». (b) Ne pas écrire la conversion en place
  (`convertir_operande` qui garde la valeur dans un local) : le cas sous arrêts rend `ta` répétés
  plus de dix fois — le dire. (c) Retirer le `in.poll()` d'`indexOf` : le cas des 8 Mi unités rend
  `Normal` au premier `eval`. (d) Convertir `undefined` par `ToNumber` dans le répartiteur :
  `slice(0, NaN)` et `slice(1)` se confondent. **Celles de 11a, faites ici avec leurs cas** : (e) ne
  pas envelopper dans `push_frame` : `typeof this` rend `string`. (f) Laisser `lire` chercher une
  chaîne sur `object_proto` : `'abc'.f()` lève. (g) Retirer la garde Box String d'`ecrire` :
  `b[1] = 'z'` écrit. (h) Ne pas tracer `prim_` : `web_js_string_a_string_box_survives_the_gc_torture`
  DOIT rapporter sous ASan — le dire s'il ne le fait pas.
- [ ] **Step 6 : vérifications** (noms des natifs : `nat_string_*` → 0 hors de `src/web/js/`).
- [ ] **Step 7 : commit** — `feat(js): String et String.prototype, le receveur converti par le repartiteur`.

---

### Task 11f : `Number`, `Boolean`, `Math`, et les globales

**Files :** Create `src/web/js/natives_number.cpp`, `tests/test_web_js_number.cpp` (ajouts) ;
Modify `src/web/js/number.hpp/.cpp` (`nombre_fixe`, `nombre_exponentiel`, `nombre_precision`,
`prefixe_decimal`), `src/web/js/native.hpp`, `src/web/js/vm.cpp` (les constantes).

**Interfaces — `number.hpp`, ajouts (neuves)** :

```cpp
// Number.prototype.toFixed (ES5.1 §15.7.4.5), PRÉCONDITION 0 <= f <= 20 et x fini.
// ⚠️ « S'IL Y A DEUX TELS n, PRENDRE LE PLUS GRAND » : un arrondi au demi
// SUPÉRIEUR sur la valeur EXACTE. printf arrondit au PAIR sur une égalité exacte
// (mesuré glibc : "%.0f" de 0.5 -> "0", de 2.5 -> "2", "%.1f" de 0.25 -> "0.2") ;
// JS rend "1", "3", "0.3". Algorithme : les chiffres EXACTS (glibc imprime la
// décomposition exacte d'un double : "%.1100f"), puis arrondir soi-même.
[[nodiscard]] std::u16string nombre_fixe(double x, int f);
// toExponential (§15.7.4.6) : `f < 0` = « undefined » (autant de chiffres qu'il
// faut : ceux de nombre_en_texte). Même règle d'égalité (le plus grand n).
[[nodiscard]] std::u16string nombre_exponentiel(double x, int f);
// toPrecision (§15.7.4.7), 1 <= p <= 21. Même règle.
[[nodiscard]] std::u16string nombre_precision(double x, int p);
// parseFloat (§15.1.2.3) : le plus long PRÉFIXE qui est un StrDecimalLiteral
// (Infinity compris, PAS l'hexadécimal) ; `lu` = unités consommées (0 : NaN).
[[nodiscard]] double prefixe_decimal(std::u16string_view s, size_t& lu);
```

**Les natifs et leurs pièges** :

| Natif | ES5.1 | Le piège |
|---|---|---|
| `Number` (1), porteur `Global`, `definit` `NumberCtor` | §15.7.1-.2 | `Number()` → +0 ; `construire` → Box Number ; `Number.prototype`/`constructor` par `kLiensDeConstructeurs` (11b) |
| `Number.prototype.toString(radix)` (1) | §15.7.4.2 | Verif `Nombre` ; radix undefined → 10 ; hors 2..36 → RangeError ; `nombre_en_base` |
| `toLocaleString` (0), `valueOf` (0) | §15.7.4.3-.4 | Verif `Nombre` |
| `toFixed` (1) | §15.7.4.5 | receveur `None`, contrôle APRÈS l'argument (étape 3 : l'ordre de la norme) ; f hors 0..20 → RangeError ; x ≥ 10²¹ → `nombre_en_texte` |
| `toExponential` (1), `toPrecision` (1) | §15.7.4.6-.7 | **Verif `Nombre` AVANT l'argument** (étape 1) ; `toPrecision(undefined)` → ToString |
| `Boolean` (1), porteur `Global`, `definit` `BooleanCtor` ; `Boolean.prototype.{toString, valueOf}` (0), porteur `BooleanProto` | §15.6 | Verif `Booleen` ; `Boolean.prototype` est l'intrinsèque `boolean_proto` (11a), DÉJÀ rangé dans `porteurs_[BooleanProto]` (11b) ; le lien `prototype`/`constructor` par `kLiensDeConstructeurs` |
| `Math.{abs, acos, asin, atan, atan2, ceil, cos, exp, floor, log, max, min, pow, round, sin, sqrt, tan}` | §15.8.2 | `ToNumber` partout (reste pour `max`/`min`) ; voir les cas |
| `parseInt` (2) | §15.1.2.2 | `ToString`, `ToNumber`→ToInt32 ; **pas d'octal** (`parseInt("08")` → 8) ; `0x` seulement pour radix 0 ou 16 ; radix 10 : `strtod` des chiffres (l'arrondi exact) |
| `parseFloat` (1), `isNaN` (1), `isFinite` (1) | §15.1.2.3-.5 | |
| `encodeURI`, `encodeURIComponent`, `decodeURI`, `decodeURIComponent` (1) | §15.1.3 | les ensembles réservés exacts ; substitut isolé ou séquence mal formée → **URIError** ; `in.poll()` |
| `escape`, `unescape` (1) | annexe B.2.1-.2 | peu coûteux : livrés |

  Les **constantes** (données, drapeaux `0`) : `Number.{MAX_VALUE, MIN_VALUE, NaN,
  NEGATIVE_INFINITY, POSITIVE_INFINITY}`, `Math.{E, LN10, LN2, LOG2E, LOG10E, PI, SQRT1_2, SQRT2}` —
  une table `inline constexpr` à taille déduite (neuve, `kConstantes[]` dans `native.hpp` :
  `{Porteur, nom, double}`), lue par l'installateur. `Math` et `JSON` (13) sont des **Box** de
  classe `Math` / `Json` (pour `[object Math]`), créées par le constructeur de la Vm et rangées
  dans `porteurs_[Math]` (ici) / `porteurs_[Json]` (13) **avant** `installer_natifs()` (11b), puis
  posées sur le global (`kWritable | kConfigurable`) ; `Math.random` est en **14**.

- [ ] **Step 1 : les cas** (ajoutés à `tests/test_web_js_number.cpp`) :

```cpp
TEST(web_js_number_to_fixed_takes_the_larger_n_on_a_tie) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"(0.5).toFixed(0) + ',' + (2.5).toFixed(0) + ',' + (0.25).toFixed(1) + ',' + (-2.5).toFixed(0)"),
           std::string("1,3,0.3,-3"));
  CHECK_EQ(jstest::ev(vm, u"(1.005).toFixed(2) + ',' + (1.45).toFixed(1) + ',' + (1e21).toFixed(2) + ',' + (0).toFixed(2)"),
           std::string("1.00,1.4,1e+21,0.00"));
  CHECK_EQ(jstest::ev(vm, u"(123.456).toExponential(2) + ',' + (0).toExponential() + ',' + (1.5).toPrecision(1)"),
           std::string("1.23e+2,0e+0,2"));
  CHECK_EQ(jstest::ev(vm, u"(255).toString(16) + (255).toString() + (0.5).toString(2)"), std::string("ff2550.1"));
  CHECK_EQ(jstest::ev(vm, u"(1).toFixed(21)"), std::string("THROW"));
  CHECK_EQ(jstest::ev(vm, u"Number.prototype.toPrecision.call('x', { valueOf: function(){ throw 1 } })"), std::string("THROW"));
  CHECK_EQ(jstest::ev(vm, u"var log = ''; try { Number.prototype.toPrecision.call('x', { valueOf: function(){ log += 'v'; return 1 } }) }"
                          u" catch (e) {} log"), std::string(""));   // Verif AVANT l'argument (§15.7.4.7 étape 1)
}

TEST(web_js_number_math_has_its_es51_edges) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"'' + Math.round(0.49999999999999994) + Math.round(-0.4) + (1 / Math.round(-0.4)) + Math.round(2.5) + Math.round(-2.5)"),
           std::string("00-Infinity3-2"));   // ⚠️ floor(x + 0.5) rend 1 pour le premier
  CHECK_EQ(jstest::ev(vm, u"'' + Math.pow(1, NaN) + Math.pow(1, Infinity) + Math.pow(-1, -Infinity)"), std::string("NaNNaNNaN"));   // C rend 1
  CHECK_EQ(jstest::ev(vm, u"'' + Math.max() + Math.min() + Math.max(1, NaN, 3) + (1 / Math.max(-0, 0))"),
           std::string("-InfinityInfinityNaNInfinity"));
  CHECK_EQ(jstest::ev(vm, u"Object.prototype.toString.call(Math)"), std::string("[object Math]"));
}

TEST(web_js_number_globals_parse_and_encode) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('08') + parseInt('0x1f') + parseInt('1f', 16) + parseInt('  -12px') + parseInt('z', 37)"),
           std::string("83131-12NaN"));
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('123456789012345678901234567890')"), std::string("1.2345678901234568e+29"));
  CHECK_EQ(jstest::ev(vm, u"'' + parseFloat('3.14abc') + parseFloat('-Infinityx') + parseFloat('0x10') + parseFloat('.5e1')"),
           std::string("3.14-Infinity05"));
  CHECK_EQ(jstest::ev(vm, u"isNaN('x') + ',' + isFinite('1e3')"), std::string("true,true"));
  CHECK_EQ(jstest::ev(vm, u"encodeURIComponent('a b&é/') + encodeURI('a b&é/')"), std::string("a%20b%26%C3%A9%2Fa%20b&%C3%A9/"));
  // decodeURIComponent décode `%2F` (son ensemble réservé est VIDE, §15.1.3.2) ; decodeURI le garde.
  CHECK_EQ(jstest::ev(vm, u"decodeURIComponent('%C3%A9%2F') + decodeURI('%2F')"), std::string("é/%2F"));
  CHECK_EQ(jstest::ev_err(vm, u"encodeURIComponent('\\uD800')").rfind("URIError", 0), 0u);   // le nom vient du prototype
  CHECK_EQ(jstest::ev(vm, u"var r = 'ok'; try { decodeURIComponent('%C3') } catch (e) { r = 'err' } r"), std::string("err"));
  CHECK_EQ(jstest::ev(vm, u"escape('a b+é') + unescape('%u00E9%41')"), std::string("a%20b+%E9éA"));
  CHECK_EQ(jstest::ev(vm, u"new Number(3) + 1 + typeof new Boolean(false) + !!new Boolean(false)"), std::string("4objecttrue"));
  // LE LIEN CONSTRUCTEUR <-> PROTOTYPE (kLiensDeConstructeurs, 11b), pour les deux.
  CHECK_EQ(jstest::ev(vm, u"var p = Number.prototype; Number.prototype = 1; '' + (Number.prototype === p) + (p.constructor === Number)"),
           std::string("truetrue"));
  CHECK_EQ(jstest::ev(vm, u"var q = Boolean.prototype; Boolean.prototype = 1; '' + (Boolean.prototype === q) + (q.constructor === Boolean)"),
           std::string("truetrue"));
}

// --- DÉPLACÉS DE 11a ET 11b : ils lisent `Number.prototype`, qui n'existe comme
// EXPRESSION qu'ici (le code exercé -- lire sur number_proto, push_frame,
// Object.prototype.toString d'une primitive -- est livré par 11a et 11b). ---
TEST(web_js_number_a_primitive_number_finds_its_prototype_and_a_boxed_this) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"Number.prototype.g = function(){ return 'N' }; (4).g()"), std::string("N"));
  CHECK_EQ(jstest::ev(vm, u"Number.prototype.t = function(){ return typeof this }; (1).t()"), std::string("object"));
  CHECK_EQ(jstest::ev(vm, u"var t = ({}).toString; Number.prototype.t = t; (5).t()"), std::string("[object Number]"));
}
```

- [ ] **Step 2 : rouge.** **Step 3 : implémenter.** **Step 4 : Release ET Debug.**
- [ ] **Step 5 : discrimination.** (a) `nombre_fixe` par `snprintf("%.*f")` : « 1,3,0.3,-3 »
  rougit. (b) `Math.round` par `floor(x + 0.5)` : le premier chiffre rougit. (c) `Math.pow` par
  `std::pow` nu : « NaNNaNNaN » rougit. (d) `toPrecision` sans Verif : le `log` vaut `v`.
- [ ] **Step 6 : vérifications.** Noms neufs (`nombre_fixe`, `nombre_exponentiel`,
  `nombre_precision`, `prefixe_decimal`, `kConstantes`) → 0 hors de `src/web/js/` ; `hermeticite.py`,
  `couches.py --strict`. **Step 7 : commit** — `feat(js): Number, Boolean, Math et les globales`.

---
### Task 12a : l'amorce — `%nom(…)`, le Chunk d'amorce, les deux constructeurs, le refus nommé, les erreurs

**Pourquoi** (§12.3, §12.4, §12.2) : tout ce qui appelle du JavaScript s'écrit en JavaScript, et ce
JavaScript a besoin de primitives que le langage n'expose pas. ⚠️ **Affinement de la découpe** :
le brief mettait en 12a l'amorce ET les descripteurs ; ils sont ici en deux tâches — **12a** le
mécanisme (et les erreurs, qui le prouvent), **12b** les descripteurs et les habillages, **12c**
`Array` (le 12b du brief).

**Files :**
- Modify : `src/web/js/ast.hpp` (`AstKind::Intrinsic`, `kFunBuiltin`), `src/web/js/ast_parser.hpp/.cpp`
  (le drapeau d'amorce), `src/web/js/compiler.hpp/.cpp` (`CompileMode::Bootstrap`, la table
  latérale), `src/web/js/opcode.hpp` (`CallIntrinsic` EN FIN), `src/web/js/chunk.hpp/.cpp`
  (`noms_appeles`, `callee_name_at`), `src/web/js/heap.hpp/.cpp` (`new_chunk` : un 5e vecteur),
  `src/web/js/object.hpp/.cpp` (`Fun::mark_bootstrap_constructor`, `Obj::set_own_value`),
  `src/web/js/native.hpp`, `src/web/js/vm.hpp/.cpp`
- Create : `src/web/js/bootstrap.hpp`, `src/web/js/builtins_boot.cpp`, `src/web/js/noms_connus.hpp`,
  `src/web/js/natives_intrinsics.cpp`
- Test : `tests/test_web_js_lib.cpp`, `tests/test_web_js_bench.cpp` (le banc de l'amorce),
  `tests/test_web_js_vm.cpp` (UN `CHECK` réécrit : le message du refus nommé, Step 4)

⚠️ **`Obj::set_own_value` naît ICI** (et non en 11b) : son premier appelant de production est
`%Install`, qui fixe la `length` d'une fonction préexistante.

**Interfaces :**

```cpp
// ast.hpp -- AstKind, EN FIN de la liste des expressions (après Sequence) :
  Intrinsic,   // `%nom(a…)` -- AMORCE SEULEMENT (§12.4) : str = nom ; list = arguments
// FunFlag :
  kFunBuiltin = 128,            // posé par le COMPILATEUR en mode Bootstrap sur CHAQUE
                                // fonction : `this` BRUT (une intégrée n'est pas du « code de
                                // fonction » au sens du §10.4.3), PAS de `prototype`, PAS de
                                // [[Construct]] sauf Fun::mark_bootstrap_constructor()

// ast_parser.hpp -- le constructeur gagne un paramètre à défaut :
  // `amorce` : la syntaxe `%nom(…)` est reconnue en position d'expression
  // primaire. Faux pour tout script d'utilisateur : `%` n'y commence rien, et
  // l'erreur d'analyse est l'ordinaire (§12.4).
  explicit AstParser(std::u16string_view source, bool amorce = false);

// compiler.hpp
enum class CompileMode : uint8_t { Program, Eval, Function, Bootstrap };

// opcode.hpp -- EN FIN, après Tremplin ; le static_assert de la DERNIÈRE ligne passe à
// CallIntrinsic, et un static_assert d'opérande : op_porte_son_nom(Op::CallIntrinsic, "CallIntrinsic").
//   CallIntrinsic (U32U8 : u32 = NativeId, u8 = argc). a1…an -> r. Le natif est appelé
//   avec un receveur undefined HORS PILE, par appeler_natif(…, operandes_en_place = true, …)
//   -- ses arguments convertis EN PLACE, comme ceux de Call (11b : le paramètre explicite).
// ⚠️ `%Call(f, t, a…)` N'EST PAS une intrinsèque native : le compilateur l'émet comme un
// appel ORDINAIRE (f, t, a…, Call n) -- un natif ne peut pas appeler de JS, et l'amorce ne
// peut pas compter sur `Function.prototype.call`, qu'un script peut écraser.

// chunk.hpp -- Chunk, ajouts :
  // LA TABLE LATÉRALE DU REFUS NOMMÉ (§12.2, décision contestée n° 8) : pour
  // chaque `Call` dont l'appelé est `o.nom`, (pc du Call, indice de `nom` dans
  // constantes), triée par pc. Lue SEULEMENT par la rédaction d'un message.
  std::vector<std::pair<uint32_t, uint32_t>> noms_appeles;
  [[nodiscard]] Str* callee_name_at(uint32_t pc) const;   // nullptr si l'appel n'est pas nommé

// heap.hpp -- new_chunk, un 5e paramètre (chargé avec les quatre autres) :
  [[nodiscard]] Chunk* new_chunk(std::vector<uint8_t> code, std::vector<Value> constantes,
                                 std::vector<FunctionTemplate> gabarits,
                                 std::vector<std::pair<uint32_t, uint32_t>> lignes,
                                 std::vector<std::pair<uint32_t, uint32_t>> noms_appeles = {});

// object.hpp -- Obj, partie publique (NEUVE ici : premier appelant, %Install) :
  // LA SEULE ÉCRITURE D'UN NATIF SUR LA VALEUR d'une propriété de données
  // EXISTANTE (Global Constraints : jamais un champ) ; `p` appartient à CET objet.
  // Appelle Heap::note_write(this) : l'époque Debug la compte (R6). Ignore
  // `writable` : c'est une écriture INTERNE (la `length` d'une intégrée).
  void set_own_value(Property* p, Value v);

// object.hpp -- Fun, ajouts :
  // Une fonction de l'amorce posée comme CONSTRUCTEUR (%InstallCtor : Error…).
  void mark_bootstrap_constructor() { constructeur_amorce_ = true; }
  [[nodiscard]] bool is_bootstrap_constructor() const { return constructeur_amorce_; }
  bool constructeur_amorce_ = false;   // (privé)
```

```cpp
// src/web/js/bootstrap.hpp -- LE CHUNK D'AMORCE (§12.3).
#pragma once
#include "web/engine/interrupt.hpp"
#include "web/js/compiler.hpp"
#include "web/js/heap.hpp"

namespace sshos::web::js {

// Compile la source de builtins_boot.cpp en mode Bootstrap. nullptr sur erreur,
// `err` renseignée -- ⚠️ UNE ERREUR ICI EST UN DÉFAUT DE CONSTRUCTION, jamais une
// rangée de page (§12.3) : le cas web_js_the_bootstrap_source_compiles la fait
// échouer au démarrage de la suite. Même contrat que Compiler::compile (Chunk* nu,
// §9.2). Appelant de production : Vm::Vm(Heap&) ; en phase C, WindowHeap.
[[nodiscard]] Chunk* compile_bootstrap(Heap& h, Interrupt& in, CompileError& err);

}  // namespace sshos::web::js
```

```cpp
// src/web/js/noms_connus.hpp -- LE REFUS NOMMÉ (§5.2, §12.2) : les noms postérieurs
// à ES5.1 qu'une page réelle teste ou appelle -- une LISTE EXPLICITE (D.2 m18 : le
// domaine « noms d'ES5.1 non implémentés » est vide par la décision 1). ⚠️ AUCUNE SOUCHE : cette table n'est
// lue QUE par la rédaction d'un message (TypeError « n'est pas une fonction »,
// ReferenceError d'un global) ; `'find' in Array.prototype` reste FAUX, et un
// polyfill s'installe. Taille déduite de l'initialisateur (§6.3).
#pragma once
#include <string_view>
#include "web/js/native.hpp"

namespace sshos::web::js {

struct NomConnu { Porteur porteur; std::u16string_view nom; std::u16string_view edition; };

inline constexpr NomConnu kNomsConnus[] = {
  {Porteur::Global, u"Symbol", u"ES2015"}, {Porteur::Global, u"Map", u"ES2015"},
  {Porteur::Global, u"Set", u"ES2015"}, {Porteur::Global, u"WeakMap", u"ES2015"},
  {Porteur::Global, u"WeakSet", u"ES2015"}, {Porteur::Global, u"Promise", u"ES2015"},
  {Porteur::Global, u"Proxy", u"ES2015"}, {Porteur::Global, u"Reflect", u"ES2015"},
  {Porteur::Global, u"ArrayBuffer", u"ES2015"}, {Porteur::Global, u"Uint8Array", u"ES2015"},
  {Porteur::Global, u"globalThis", u"ES2020"}, {Porteur::Global, u"BigInt", u"ES2020"},
  {Porteur::Global, u"Intl", u"ECMA-402"},
  {Porteur::ObjectCtor, u"assign", u"ES2015"}, {Porteur::ObjectCtor, u"setPrototypeOf", u"ES2015"},
  {Porteur::ObjectCtor, u"is", u"ES2015"}, {Porteur::ObjectCtor, u"entries", u"ES2017"},
  {Porteur::ObjectCtor, u"values", u"ES2017"}, {Porteur::ObjectCtor, u"fromEntries", u"ES2019"},
  {Porteur::ObjectCtor, u"getOwnPropertyDescriptors", u"ES2017"},
  {Porteur::ArrayCtor, u"from", u"ES2015"}, {Porteur::ArrayCtor, u"of", u"ES2015"},
  {Porteur::ArrayProto, u"find", u"ES2015"}, {Porteur::ArrayProto, u"findIndex", u"ES2015"},
  {Porteur::ArrayProto, u"fill", u"ES2015"}, {Porteur::ArrayProto, u"includes", u"ES2016"},
  {Porteur::ArrayProto, u"entries", u"ES2015"}, {Porteur::ArrayProto, u"keys", u"ES2015"},
  {Porteur::ArrayProto, u"values", u"ES2015"}, {Porteur::ArrayProto, u"copyWithin", u"ES2015"},
  {Porteur::ArrayProto, u"flat", u"ES2019"}, {Porteur::ArrayProto, u"flatMap", u"ES2019"},
  {Porteur::ArrayProto, u"at", u"ES2022"},
  {Porteur::StringCtor, u"fromCodePoint", u"ES2015"}, {Porteur::StringCtor, u"raw", u"ES2015"},
  {Porteur::StringProto, u"startsWith", u"ES2015"}, {Porteur::StringProto, u"endsWith", u"ES2015"},
  {Porteur::StringProto, u"includes", u"ES2015"}, {Porteur::StringProto, u"repeat", u"ES2015"},
  {Porteur::StringProto, u"codePointAt", u"ES2015"}, {Porteur::StringProto, u"normalize", u"ES2015"},
  {Porteur::StringProto, u"padStart", u"ES2017"}, {Porteur::StringProto, u"padEnd", u"ES2017"},
  {Porteur::StringProto, u"trimStart", u"ES2019"}, {Porteur::StringProto, u"trimEnd", u"ES2019"},
  {Porteur::StringProto, u"replaceAll", u"ES2021"}, {Porteur::StringProto, u"matchAll", u"ES2020"},
  {Porteur::StringProto, u"at", u"ES2022"},
  {Porteur::NumberCtor, u"isInteger", u"ES2015"}, {Porteur::NumberCtor, u"isFinite", u"ES2015"},
  {Porteur::NumberCtor, u"isNaN", u"ES2015"}, {Porteur::NumberCtor, u"isSafeInteger", u"ES2015"},
  {Porteur::NumberCtor, u"parseFloat", u"ES2015"}, {Porteur::NumberCtor, u"parseInt", u"ES2015"},
  {Porteur::Math, u"trunc", u"ES2015"}, {Porteur::Math, u"sign", u"ES2015"},
  {Porteur::Math, u"cbrt", u"ES2015"}, {Porteur::Math, u"log2", u"ES2015"},
  {Porteur::Math, u"log10", u"ES2015"}, {Porteur::Math, u"hypot", u"ES2015"},
  {Porteur::Math, u"imul", u"ES2015"}, {Porteur::Math, u"clz32", u"ES2015"},
  {Porteur::Math, u"fround", u"ES2015"},
};

}  // namespace sshos::web::js
```

**`vm.hpp` — les deux constructeurs** (R3 ; ils REMPLACENT `explicit Vm(Heap& h)`) :

```cpp
  // COMPILE SA PROPRE AMORCE (commodité des tests : `Heap h; Vm vm(h);`). Une
  // amorce qui ne compile pas, ou qui lève en s'exécutant : naufrage_ -- tout
  // eval() avorte (un défaut de construction, jamais une rangée de page).
  explicit Vm(Heap& h);
  // INSTANCIE L'AMORCE PARTAGÉE : exécute `amorce` (un Chunk compilé par
  // compile_bootstrap SUR CE TAS) une fois, avec SA chaîne de portée -- le
  // bytecode est partageable, les fermetures ne le sont pas (§12.3).
  // ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est bind::WindowHeap
  // (phase C) ; retirer cette mention à son arrivée. D'ici là, seuls les tests.
  Vm(Heap& h, Chunk* amorce);
  [[nodiscard]] bool compiled_its_own_bootstrap_for_tests() const { return amorce_propre_; }
// … privé :
  // Exécute le programme d'amorce (§12.3) sous une Interrupt locale sans source :
  // la machine tourne DANS le constructeur. Faux : naufrage_.
  [[nodiscard]] bool executer_amorce(Chunk* c);
  Chunk* amorce_ = nullptr;         // TRACÉ : tenu jusqu'à ce que les fermetures le tiennent, et après
  bool amorce_propre_ = false;
  Fun* aide_tableau_ = nullptr;     // %RegisterHelper("ArrayLikeToDense", …), 12b -- TRACÉ
```

**La syntaxe et la compilation.** `Descente::primaire()` (ast_parser.cpp:1315), en mode amorce
seulement : `Punct::Percent` suivi d'un `Ident` puis `(` → un nœud `Intrinsic` (arguments comme
ceux d'un appel, `kMaxNestingDepth` compris). Le compilateur, en mode `Bootstrap` : pose
`kFunBuiltin` sur chaque gabarit ; résout `Intrinsic` — `Call` → l'appel ordinaire ; sinon la ligne
de `kNatives` de porteur `Intrinseque` et de même nom (recherche linéaire : < 100 lignes), un nom
inconnu ou un nombre d'arguments ≠ `arite` → erreur de compilation nommée (« intrinsèque inconnue
%X ») ; émet les arguments puis `CallIntrinsic id argc`. Dans TOUS les modes : `chaine_gauche`
(compiler.cpp:560) range `(pc du Call, nom)` dans `noms_appeles` quand l'appelé est un `Member`.

**La machine.** `Op::CallIntrinsic` → `appeler_natif(f_intrinseque, Value(), kHorsPile, base,
argc, /*operandes_en_place*/ true, RetourVers::Pile, base)` — ⚠️ `true` est PORTEUR : avec un
receveur `kHorsPile`, c'est lui qui envoie les arguments dans la branche EN PLACE de 11b, où
`%ToString(objet)` tourne le `toString` de l'utilisateur par trame, reprenable (cas
`web_js_an_intrinsic_converts_its_argument_in_place_under_torture_and_interruptions`). ⚠️
`appeler_natif` prend une `Fun*` : l'installateur crée UNE
`Fun` par intrinsèque (porteur `Intrinseque`), rangée dans un tableau `intrinseques_amorce_`
indexé par `NativeId` (TRACÉ), jamais posée sur un objet. `push_frame` : `kFunBuiltin` → `this`
BRUT (pas de global, pas d'enveloppe). `creer_fonction` : `kFunBuiltin` → pas de `prototype`.
`op_appel` (New) : `kFunBuiltin` sans `is_bootstrap_constructor()` → TypeError.

**Le refus nommé (R8)** : UNE aide, `const NomConnu* nom_connu(const Value& receveur, const Str*
nom) const` (neuve, privée de `Vm`) — **la seule à lire `kNomsConnus`** (Global Constraints) : pour
chaque ligne du même nom, le porteur correspond si (prototype) la chaîne du receveur — celle de sa
primitive pour une primitive — contient `porteurs_[p]`, ou (constructeur, `Math`) le receveur EST
`porteurs_[p]`, ou (`Global`, receveur `undefined`) la ligne est de porteur `Global` ; elle rend la
ligne, ou `nullptr`. Ses DEUX appelants : dans `op_appel`, quand l'appelé n'est pas une fonction,
`message_non_fonction(receveur, chunk->callee_name_at(ip_))` (neuve, privée) appelle `nom_connu` →
« `Array.prototype.find` n'existe pas au jalon 3 (ES2015) » ; sinon « `nom` n'est pas une
fonction » ; sans nom, le message de la phase A. Dans `op_nom`, le ReferenceError d'un nom
introuvable appelle `nom_connu(Value(), nom)` → « `Map` n'existe pas au jalon 3 (ES2015) ».

**Les intrinsèques de cette tâche** (porteur `Intrinseque`, `natives_intrinsics.cpp`) :

| `%nom` | arité | Ce qu'elle fait |
|---|---|---|
| `Install(porteur, nom, f, longueur)` | 4 | `porteur` : le nom d'amorce (`kNomsDePorteurs`) ; pose `f` sous `nom` (`kWritable \| kConfigurable`), fixe sa `length` (sa propriété existe, non inscriptible : écriture INTERNE par `set_own_value`, sur `find_own(vm.atome(Vm::kLength))`) |
| `InstallCtor(nom, f, genre, longueur)` | 4 | un constructeur d'erreur : `global[nom] = f`, `f.prototype = error_proto[genre]` (drapeaux 0), `error_proto[genre].constructor = f`, `mark_bootstrap_constructor()` |
| `ToString(x)` / `ToNumber(x)` / `ToObject(x)` | 1 | arg `ToString` / `ToNumber` / `ToObject` ; ⚠️ `undefined` arrive tel quel (règle de `Coerce`) : `ToString` le rend `"undefined"`, `ToNumber` `NaN` |
| `ToUint32(x)`, `ToInteger(x)` | 1 | arg `ToNumber` |
| `CheckCoercible(x)` | 1 | `null`/`undefined` → TypeError ; rend `x` |
| `IsCallable(x)` | 1 | `typeof x === 'function'` sans lire de propriété |
| `ThrowTypeError(m)`, `ThrowRangeError(m)` | 1 | lèvent, le message `ToString` |
| `NewError(genre)` | 1 | une Box Error de prototype `error_proto[genre]` |
| `DefineData(o, nom, v, drapeaux)` | 4 | pose/écrase une propriété de données PROPRE (interne : ignore `writable`) — pour `message` |

**L'amorce** (`builtins_boot.cpp`) — la forme, et les erreurs en entier :

```cpp
// src/web/js/builtins_boot.cpp -- LA SOURCE DE L'AMORCE (§12.3). ⚠️ `inline
// constexpr std::u16string_view` : AUCUN constructeur global (le démon lie tout
// src/). ⚠️ L'AMORCE NE LIT AUCUN NOM GLOBAL (Global Constraints) : un script peut
// écraser Object, Math, TypeError ou Function.prototype.call. `undefined` s'écrit
// `void 0`. Une seule IIFE : aucune `var` de tête ne fuit dans le global.
#include "web/js/bootstrap.hpp"

namespace sshos::web::js {
namespace {
inline constexpr std::u16string_view kSourceAmorce = uR"js((function () {
  function estObjet(x) { return (typeof x === 'object' && x !== null) || typeof x === 'function'; }

  // --- les erreurs (ES5.1 §15.11 ; D.2 m23 : Error.prototype.toString lit name et
  // message, qui peuvent être des accesseurs -- donc en JavaScript) ---
  function fabriquer(genre, nom) {
    var E = function (message) {
      var o = %NewError(genre);
      if (message !== void 0) %DefineData(o, 'message', %ToString(message), 5);   // kWritable | kConfigurable
      return o;
    };
    %InstallCtor(nom, E, genre, 1);
  }
  fabriquer(0, 'Error'); fabriquer(1, 'TypeError'); fabriquer(2, 'RangeError');
  fabriquer(3, 'SyntaxError'); fabriquer(4, 'ReferenceError'); fabriquer(5, 'EvalError');
  fabriquer(6, 'URIError');

  %Install('ErrorProto', 'toString', function () {
    var O = this;
    if (!estObjet(O)) %ThrowTypeError('Error.prototype.toString exige un objet');
    var nom = O.name;
    nom = nom === void 0 ? 'Error' : %ToString(nom);
    var msg = O.message;
    msg = msg === void 0 ? '' : %ToString(msg);
    if (nom === '') return msg;
    if (msg === '') return nom;
    return nom + ': ' + msg;
  }, 0);
})();)js";
}  // namespace

Chunk* compile_bootstrap(Heap& h, Interrupt& in, CompileError& err) {
  return Compiler::compile(h, kSourceAmorce, CompileMode::Bootstrap, in, err);
}

}  // namespace sshos::web::js
```

  (⚠️ L'ordre des genres est celui d'`ErrorKind` (vm.hpp:38) ; `ErrorProto` est un porteur NEUF de
  `Porteur` (avec son nom d'amorce `"ErrorProto"` et l'affichage `"Error.prototype"`) qui désigne
  `error_proto[0]`. `Error.prototype.message` = `""` est posé par le constructeur de la Vm (ES5.1
  §15.11.4.3).)

- [ ] **Step 1 : les cas** (`tests/test_web_js_lib.cpp`) :

```cpp
TEST(web_js_the_bootstrap_source_compiles) {
  Heap h;
  Interrupt in;
  CompileError err;
  Chunk* c = compile_bootstrap(h, in, err);
  if (c == nullptr) std::printf("    amorce, ligne %u : %s\n", err.line, jstest::en_utf8(err.message).c_str());
  REQUIRE(c != nullptr);
  Vm a(h, c), b(h, c);                                  // UNE amorce, DEUX Vm
  CHECK(!a.compiled_its_own_bootstrap_for_tests());
  CHECK_EQ(ev(a, u"Error.prototype.x = 1; typeof TypeError"), std::string("function"));
  CHECK_EQ(ev(b, u"typeof Error.prototype.x"), std::string("undefined"));   // ses objets à elle
  Heap h2;
  Vm v(h2);
  CHECK(v.compiled_its_own_bootstrap_for_tests());
}

// L'AMORCE NE LIT AUCUN NOM GLOBAL : chaque GetName/SetName/TypeofName/
// GetNameCall/DeleteName du Chunk désigne un nom DÉCLARÉ quelque part dans
// l'amorce (paramètre, var, fonction, let/const) ou `arguments`.
TEST(web_js_the_bootstrap_reads_no_global_name) {
  Heap h;
  Interrupt in;
  CompileError err;
  Chunk* c = compile_bootstrap(h, in, err);
  REQUIRE(c != nullptr);
  std::set<std::string> declares = {"arguments"};
  auto u8 = [](const Str* s) { return jstest::en_utf8(s->view()); };
  for (const FunctionTemplate& g : c->gabarits) {
    if (g.nom) declares.insert(u8(g.nom));
    for (Str* p : g.parametres) declares.insert(u8(p));
    for (Str* v : g.vars) declares.insert(u8(v));
  }
  const std::string d = disassemble_for_tests(*c);
  std::istringstream lignes(d);
  std::string l, fautifs;
  while (std::getline(lignes, l)) {
    std::istringstream mots(l);
    std::string op, nom;
    mots >> op >> nom;
    if (op == "DeclLexical") declares.insert(nom);
  }
  std::istringstream lignes2(d);
  while (std::getline(lignes2, l)) {
    std::istringstream mots(l);
    std::string op, nom;
    mots >> op >> nom;
    if ((op == "GetName" || op == "GetNameCall" || op == "SetName" || op == "TypeofName" || op == "DeleteName") &&
        !declares.count(nom))
      fautifs += nom + " ";
  }
  if (!fautifs.empty()) std::printf("    noms globaux lus par l'amorce : %s\n", fautifs.c_str());
  CHECK(fautifs.empty());
}

TEST(web_js_a_user_script_cannot_call_an_intrinsic) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"%ToString(1)").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(ev_err(vm, u"eval('%NewError(0)')").rfind("SyntaxError", 0), 0u);
}

TEST(web_js_errors_are_constructed_by_the_bootstrap) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var e = new TypeError('m'); e.message + (e instanceof Error) + e.name + Object.prototype.toString.call(e)"),
           std::string("mtrueTypeError[object Error]"));
  CHECK_EQ(ev(vm, u"'' + new Error('a') + '|' + RangeError('b') + '|' + new Error()"), std::string("Error: a|RangeError: b|Error"));
  CHECK_EQ(ev(vm, u"new Error().hasOwnProperty('message') + ',' + (Error.prototype.message === '')"), std::string("false,true"));
  CHECK_EQ(ev(vm, u"new Error({ toString: function(){ return 'z' } }).message"), std::string("z"));
  CHECK_EQ(ev(vm, u"var r; try { null.x } catch (e) { r = (e instanceof TypeError) + e.constructor.length } r"), std::string("true1"));
  CHECK_EQ(ev(vm, u"var r; try { encodeURIComponent('\\uD800') } catch (e) { r = e instanceof URIError } r"), std::string("true"));
  CHECK_EQ(ev(vm, u"Error.prototype.toString.call({ name: 'N', message: 'M' })"), std::string("N: M"));
  CHECK_EQ(ev(vm, u"new (Error.prototype.toString)()"), std::string("THROW"));   // une intégrée non constructeur
  CHECK_EQ(ev(vm, u"'prototype' in Error.prototype.toString"), std::string("false"));
  CHECK_EQ(ev(vm, u"Error.prototype.toString.call(1)"), std::string("THROW"));   // this BRUT : pas d'enveloppe
}

// LE PENDANT DE 11b POUR CallIntrinsic : `%ToString(objet)` (dans le constructeur
// d'Error de l'amorce) convertit son argument EN PLACE, reprenable -- sous torture,
// et avec un arrêt à CHAQUE consultation, ni perdu ni rejoué.
TEST(web_js_an_intrinsic_converts_its_argument_in_place_under_torture_and_interruptions) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  int appels = 0;
  Interrupt in([&] { return (++appels % 2) == 0; });
  Completion c = vm.eval(u"var log = '', s = ''; for (var i = 0; i < 10; i++)"
                         u" s += new Error({ toString: function(){ log += 't'; return 'm' + i } }).message; s + log", in);
  int reprises = 0;
  while (c.kind == Completion::Kind::Interrupted && reprises < 100000) {
    ++reprises;
    Interrupt suite([&] { return (++appels % 2) == 0; });
    c = vm.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(jstest::texte(c.value), std::string("m0m1m2m3m4m5m6m7m8m9tttttttttt"));   // un `t` par appel : jamais rejoué
  CHECK(reprises > 0);
  CHECK(h.collections_for_tests() > 100);
}

// R8 (§5.2, §12.2) : un message qui NOMME ce qui manque -- sans aucune souche.
TEST(web_js_a_post_es51_name_is_refused_by_name_without_a_stub) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"[].find(function(){})"), std::string("TypeError: `Array.prototype.find` n'existe pas au jalon 3 (ES2015)"));
  CHECK_EQ(ev_err(vm, u"'abc'.startsWith('a')"), std::string("TypeError: `String.prototype.startsWith` n'existe pas au jalon 3 (ES2015)"));
  CHECK_EQ(ev_err(vm, u"Object.assign({}, {})"), std::string("TypeError: `Object.assign` n'existe pas au jalon 3 (ES2015)"));
  CHECK_EQ(ev_err(vm, u"new Map()"), std::string("ReferenceError: `Map` n'existe pas au jalon 3 (ES2015)"));
  CHECK_EQ(ev(vm, u"typeof Map === 'undefined'"), std::string("true"));
  // `Array.prototype` comme EXPRESSION exige le global `Array` (12c, APRÈS cette tâche
  // dans l'entrelacement) : le prototype est atteint par un littéral.
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf([]).find ? 1 : 2"), std::string("2"));
  CHECK_EQ(ev(vm, u"'find' in Object.getPrototypeOf([])"), std::string("false"));
  CHECK_EQ(ev_err(vm, u"({}).foo()"), std::string("TypeError: `foo` n'est pas une fonction"));
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf([]).find = function(){ return 1 }; [].find()"), std::string("1"));   // le polyfill s'installe
}
```

  (Ajouter `#include <set>`, `#include <sstream>`, `#include <cstdio>` en tête du fichier.)
- [ ] **Step 2 : rouge.**
- [ ] **Step 3 : implémenter**, dans cet ordre : `AstKind::Intrinsic` (le `switch` du compilateur
  et du rendu S-expression rougissent : le garde), le drapeau d'amorce, `CallIntrinsic`, la table
  latérale, les intrinsèques, les deux constructeurs, `executer_amorce` (le corps d'`eval()` après la
  compilation, factorisé : `remonter` puis la trame `Fin` et `dispatch`, sous `Interrupt` locale).
- [ ] **Step 4 : Release ET Debug, et la suite ENTIÈRE** : chaque `Vm` compile désormais son
  amorce — regarder les durées des cas de la phase A qui créent des centaines de Vm (le banc du
  refus : `web_js_vm_a_refused_allocation_replays_no_side_effect_*`, 213 et 64 Vm). **Une rupture
  PLANIFIÉE de la phase A**, à réécrire et à dire au rapport : `tests/test_web_js_vm.cpp:520`
  attend `"undefined n'est pas une fonction"` pour `o.m()` ; le refus nommé rend désormais
  `` "`m` n'est pas une fonction" `` — remplacer l'attendu par
  `` std::string("`m` n'est pas une fonction") `` (ASCII : `utf16_en_ascii` le rend tel quel), la
  ligne `lineNumber` (3) inchangée.
- [ ] **Step 5 : discrimination.** (a) Laisser `%` accepté hors mode amorce : le cas du script
  d'utilisateur rougit. (b) Écrire `undefined` au lieu de `void 0` dans l'amorce : le cas « aucun
  nom global » NOMME `undefined`. (c) Ne pas remplir `noms_appeles` : les trois messages nommés
  rougissent. (d) Oublier `kFunBuiltin` dans `push_frame` : `Error.prototype.toString.call(1)` ne lève
  plus (le `this` enveloppé est un objet). (e) Passer `false` comme `operandes_en_place` dans
  `Op::CallIntrinsic` : `new Error({toString…}).message` et le cas sous torture et arrêts rougissent
  (Release : la conversion hors place est refusée ou fausse ; Debug : l'`assert` de précondition de
  `convertir_sans_js`). (f) Lire `kNomsConnus` ailleurs que dans `nom_connu` : la commande du Step 7
  le voit.
- [ ] **Step 6 : mesurer le coût de l'amorce** (R3) — dans `tests/test_web_js_bench.cpp`, un banc
  (il imprime, il n'échoue pas, §24.7) : `compile_bootstrap` seul, puis `Vm vm(h)` entier, dix
  passes chacun, **min et max séparés**, `/proc/loadavg` consigné (§16.2), en Release ET en Debug.
  Écrire la règle AVANT de regarder : « si le min Release de `compile_bootstrap` dépasse 2 ms, ou si
  la suite Debug a pris plus de 20 % depuis 11f, l'étape 8 s'applique ».
- [ ] **Step 7 : vérifications.** `grep -rn "kNomsConnus" src/` → `noms_connus.hpp` et UN site de
  `vm.cpp` (le corps de `nom_connu`) ; `grep -rn "push_frame" src/` → `vm.cpp` seul ; noms neufs
  (`compile_bootstrap`, `CallIntrinsic`, `noms_appeles`, `callee_name_at`, `NomConnu`, `kNomsConnus`,
  `kFunBuiltin`, `mark_bootstrap_constructor`, `is_bootstrap_constructor`,
  `compiled_its_own_bootstrap_for_tests`, `set_own_value`) → 0 ; `grep -rn "set_own_value" src/`
  → au moins un appelant de production (`natives_intrinsics.cpp`, `%Install`) ; commande n° 3
  (`builtins_boot.cpp.o` compris) ; `hermeticite.py`, `couches.py --strict`.
- [ ] **Step 8 (CONDITIONNELLE, décision contestée n° 1) : l'image d'amorce.** Si la règle de
  l'étape 6 l'exige : `struct BootstrapImage` (neuve, `bootstrap.hpp`) — `code`, `constantes`
  (`std::variant<double, std::u16string>`), `gabarits` (noms en `std::u16string`), `lignes`,
  `noms_appeles` — produite UNE fois par processus par `const BootstrapImage& bootstrap_image()`
  (statique LOCALE de fonction dans `builtins_boot.cpp`) en compilant dans un `Heap` temporaire
  puis en recopiant hors du tas ; `Chunk* seal_bootstrap(Heap&, const BootstrapImage&)` interne
  chaque nom et chaque chaîne et appelle `new_chunk`. `compile_bootstrap` devient
  `seal_bootstrap(h, bootstrap_image())`. Un cas : deux tas, deux Chunk scellés, même
  `disassemble_for_tests`. Re-mesurer, rapporter avant/après. Si la règle ne l'exige pas : NE PAS
  l'écrire (pas de code sans besoin mesuré) et rapporter les chiffres.
- [ ] **Step 9 : commit** — `feat(js): l'amorce, les intrinseques %nom, le refus nomme et les erreurs en JavaScript`.

---
### Task 12b : les descripteurs — `defineProperty`, `create`, `getOwnPropertyDescriptor`, et les habillages

**Pourquoi en JavaScript** (§12.1) : `defineProperty`, `defineProperties` et `create` LISENT un objet
descripteur dont les champs peuvent être des accesseurs. Le C++ (`%DefineOwn`) ne reçoit qu'un
descripteur DÉJÀ LU en entier : c'est ce qui rend l'entrée n° 4 de la Review Focus vraie par
construction. Et `defineProperty` est ce qui rend atteignables les accesseurs d'indice, le `length`
non inscriptible et la redéfinition d'`arguments` : trois sites de la machine changent ici.

**Files :** Modify `src/web/js/builtins_boot.cpp`, `src/web/js/native.hpp`,
`src/web/js/natives_intrinsics.cpp`, `src/web/js/object.hpp/.cpp` (`Obj::has_index_keys`),
`src/web/js/vm.cpp` ; Test `tests/test_web_js_lib.cpp`, `tests/test_web_js_string.cpp`.

**Interfaces :**

```cpp
// object.hpp, Obj -- public :
  // UNE CLÉ D'INDICE A ÉTÉ POSÉE UN JOUR sur cet objet (push_property la relève ;
  // jamais remise à faux : CONSERVATEUR). Le chemin rapide dense (12c) et celui
  // d'ajout de SetElem l'exigent FAUX sur chaque objet de la chaîne de prototypes :
  // ES5.1 §8.12.5 consulte [[GetProperty]] sur TOUTE la chaîne -- un mutateur
  // d'indice posé sur Array.prototype doit être appelé (décision contestée n° 4).
  [[nodiscard]] bool has_index_keys() const { return indices_; }
// … privé :
  bool indices_ = false;
```

**Les intrinsèques** (porteur `Intrinseque`) :

| `%nom` | arité | ES5.1 |
|---|---|---|
| `DefineOwn(O, P, champs, valeur, ecrivable, getter, setter, enumerable, configurable)` | 9 | [[DefineOwnProperty]](P, Desc, **true**) : §8.12.9 ; pour un Arr §15.4.5.1 (`length` : ToUint32 et RangeError, troncature qui s'arrête au premier non configurable ; un indice ≥ `length` non inscriptible → rejet ; un indice de la partie dense → `despecialiser(i)` puis la règle générale) ; pour un `arguments` lié §10.6 (accesseur → délier ; `value` → écrire la LIAISON ; `writable: false` → délier après) ; pour une Box String, ses indices et `length` virtuels se comparent comme des propriétés non configurables. `champs` : 1 value, 2 writable, 4 get, 8 set, 16 enumerable, 32 configurable. Rejet → **TypeError** nommée. ALLOUER D'ABORD : la clé, `despecialiser`, `reserve_own(1)`, PUIS l'écriture (`set_own_attributes` ou `add_own`/`add_accessor`). `rejouable = true`. |
| `GetOwnPropDesc(O, P)` | 2 | §15.2.3.3 étapes 3-4 : `undefined`, ou un objet NEUF `{value, writable, enumerable, configurable}` / `{get, set, enumerable, configurable}` (§8.10.4) ; les virtuelles comprises (indice dense, `length`, Box String, liaison d'`arguments`) |
| `ObjectCreate(proto)` | 1 | `new_object(proto)` (proto objet ou `null`) |
| `OwnEnumerableKeys(o)` | 1 | `Object.keys` sans contrôle (pour `defineProperties`) |
| `RegisterHelper(nom, f)` | 2 | `"ArrayLikeToDense"` → `aide_tableau_` |
| `DenseAppend(a, v)` | 2 | ajoute en queue d'un Arr NEUF de l'amorce, sans [[Put]] (une liste interne de la norme : aucun mutateur hérité ne doit tourner) |
| `StringIndexOf(s, t, pos)`, `StringSlice(s, a, b)` | 3 | pures, sur des chaînes (l'amorce ne doit pas passer par `String.prototype`, qu'un script peut écraser) |
| `SplitString(s, sep, lim)` | 3 | §15.5.4.14 pour un séparateur CHAÎNE (`""` : une unité par élément) ; `in.poll()` |
| `ExpandReplacement(rep, trouve, pos, s)` | 4 | §15.5.4.11, tableau 22 : `$$`, `$&`, `` $` ``, `$'` (et `$n` : laissé tel quel, il n'y a pas de captures sans motif) |

**L'amorce — les descripteurs, donnés EN ENTIER** (le piège : lire TOUT le descripteur, dans
l'ordre de §8.10.5, AVANT la seule écriture) :

```js
  // ToPropertyDescriptor (ES5.1 §8.10.5) -- l'ORDRE est celui de la norme :
  // enumerable, configurable, value, writable, get, set ; chacun HasProperty puis Get.
  function lireDescripteur(d) {
    if (!estObjet(d)) %ThrowTypeError('un descripteur de propriété doit être un objet');
    var champs = 0, enumerable = false, configurable = false, valeur = void 0, ecrivable = false;
    var getter = void 0, setter = void 0;
    if ('enumerable' in d) { champs |= 16; enumerable = !!d.enumerable; }
    if ('configurable' in d) { champs |= 32; configurable = !!d.configurable; }
    if ('value' in d) { champs |= 1; valeur = d.value; }
    if ('writable' in d) { champs |= 2; ecrivable = !!d.writable; }
    if ('get' in d) {
      champs |= 4; getter = d.get;
      if (getter !== void 0 && !%IsCallable(getter)) %ThrowTypeError('`get` doit être une fonction');
    }
    if ('set' in d) {
      champs |= 8; setter = d.set;
      if (setter !== void 0 && !%IsCallable(setter)) %ThrowTypeError('`set` doit être une fonction');
    }
    if ((champs & 12) && (champs & 3)) %ThrowTypeError('un descripteur ne peut pas être à la fois de données et d’accesseur');
    return [champs, valeur, ecrivable, getter, setter, enumerable, configurable];
  }
  function definir(O, nom, x) { %DefineOwn(O, nom, x[0], x[1], x[2], x[3], x[4], x[5], x[6]); }

  %Install('ObjectCtor', 'defineProperty', function (O, P, Attributes) {
    if (!estObjet(O)) %ThrowTypeError('Object.defineProperty exige un objet');
    var nom = %ToString(P);                      // §15.2.3.6 étape 2, AVANT le descripteur
    definir(O, nom, lireDescripteur(Attributes));
    return O;
  }, 3);

  // §15.2.3.7 : TOUS les descripteurs lus (étape 5), PUIS tous définis (étape 6).
  function definirPlusieurs(O, Properties) {
    if (!estObjet(O)) %ThrowTypeError('Object.defineProperties exige un objet');
    var props = %ToObject(Properties);
    var noms = %OwnEnumerableKeys(props), lus = [], i;
    for (i = 0; i < noms.length; i++) %DenseAppend(lus, lireDescripteur(props[noms[i]]));
    for (i = 0; i < noms.length; i++) definir(O, noms[i], lus[i]);
    return O;
  }
  %Install('ObjectCtor', 'defineProperties', definirPlusieurs, 2);

  %Install('ObjectCtor', 'create', function (O, Properties) {
    if (!estObjet(O) && O !== null) %ThrowTypeError('Object.create exige un objet ou null');
    var obj = %ObjectCreate(O);
    if (Properties !== void 0) definirPlusieurs(obj, Properties);
    return obj;
  }, 2);

  // §15.2.3.3 : le TYPE de O (étape 1) AVANT ToString(P) (étape 2) -- d'où
  // l'habillage (décision contestée n° 2 b).
  %Install('ObjectCtor', 'getOwnPropertyDescriptor', function (O, P) {
    if (!estObjet(O)) %ThrowTypeError('Object.getOwnPropertyDescriptor exige un objet');
    return %GetOwnPropDesc(O, %ToString(P));
  }, 2);

  // §15.2.4.3
  %Install('ObjectProto', 'toLocaleString', function () {
    var O = %ToObject(this), f = O.toString;
    if (!%IsCallable(f)) %ThrowTypeError('toString n’est pas une fonction');
    return %Call(f, O);
  }, 0);

  // L'aide d'`apply` (11d) : CreateListFromArrayLike, en JS parce que `length` et
  // les indices peuvent être des accesseurs (§12.1, ligne `apply`).
  %RegisterHelper('ArrayLikeToDense', function (o) {
    var n = %ToUint32(o.length), a = [];
    for (var i = 0; i < n; i++) %DenseAppend(a, o[i]);
    return a;
  });

  // §15.5.4.14 : limit converti (étape 5) AVANT separator (étape 8) -- d'où
  // l'habillage (décision contestée n° 2 c). Un motif : satellite.
  %Install('StringProto', 'split', function (separator, limit) {
    var S = %ToString(%CheckCoercible(this));
    var lim = limit === void 0 ? 4294967295 : %ToUint32(limit);
    var R = separator === void 0 ? void 0 : %ToString(separator);
    if (lim === 0) return [];
    if (separator === void 0) return [S];
    return %SplitString(S, R, lim);
  }, 2);

  // §15.5.4.11, forme à CHAÎNE (le satellite ajoutera la forme à motif) : la
  // PREMIÈRE occurrence ; une fonction de remplacement reçoit (trouvé, position, S).
  %Install('StringProto', 'replace', function (searchValue, replaceValue) {
    var S = %ToString(%CheckCoercible(this));
    var cherche = %ToString(searchValue);
    var fonction = %IsCallable(replaceValue);
    var rep = fonction ? replaceValue : %ToString(replaceValue);
    var pos = %StringIndexOf(S, cherche, 0);
    if (pos < 0) return S;
    var r = fonction ? %ToString(%Call(rep, void 0, cherche, pos, S)) : %ExpandReplacement(rep, cherche, pos, S);
    return %StringSlice(S, 0, pos) + r + %StringSlice(S, pos + cherche.length, S.length);
  }, 2);
```

  (⚠️ `[]` et `lus[i]` dans l'amorce : un littéral de tableau a `array_proto` pour prototype, et
  `lus[i]` (lecture) remonte la chaîne — mais AUCUNE écriture de l'amorce ne passe par [[Put]] sur
  un tableau : `%DenseAppend`. Un `estObjet` inline au lieu d'un `typeof` répété : pas de nom
  global, vérifié par le cas de 12a.)

**Les sites de `vm.cpp` :**
1. **Le refus temporaire d'`apply` (11d) DISPARAÎT** : `Lecture::ExigeJs` → si `tab` est une case
   de l'instruction (`en_place`), `appel_interne(aide_tableau_, Value(), argv + 1, 1,
   kEtapeApply)` et, au retour (étape `kEtapeApply`, neuve, au-delà de toute étape de conversion),
   la case `argv + 1` reçoit le tableau dense (EN PLACE : une conversion, l'état sûr (a) du §9.2)
   et l'étape revient à 0 ; sinon `pousser_tremplin` sur l'intrinsèque `apply` elle-même.
2. **`ecrire()` sur un indice ABSENT d'un Arr** (vm.cpp:1121-1141 ; l'écart m9 parqué à la tâche 7)
   : si un objet de la chaîne de prototypes `has_index_keys()` (ou est un Arr à partie dense non
   vide), passer par la règle générale (`trouver(o->prototype())` : mutateur hérité → appelé ;
   donnée héritée non inscriptible → ignoré).
3. **`op_elem()`, le chemin rapide d'ajout** (vm.cpp:1446) : la même condition sur la chaîne.
4. **`remonter()`, la propriété HÉRITÉE non configurable** (vm.cpp:519-527, report de la phase A) :
   ES5.1 §10.5 étape 5.e ne fait rien pour une donnée héritée inscriptible ET énumérable, puis
   l'étape 5.f fait un **[[Put]]** — qui crée une propriété PROPRE `{W, E, C}` (configurable !),
   pas la liaison non configurable d'aujourd'hui.

- [ ] **Step 1 : les cas** :

```cpp
TEST(web_js_define_property_follows_8_12_9) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = {}; Object.defineProperty(o, 'x', {value: 1}); var d = Object.getOwnPropertyDescriptor(o, 'x');"
                  u" '' + d.value + d.writable + d.enumerable + d.configurable"), std::string("1falsefalsefalse"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(o, 'x', {value: 1}); 'ok'"), std::string("ok"));     // SameValue : pas de changement
  CHECK_EQ(ev(vm, u"Object.defineProperty(o, 'x', {value: 2})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var v = 0; var p = {}; Object.defineProperty(p, 'q', {get: function(){ return 5 }, set: function(x){ v = x },"
                  u" configurable: true}); p.q = 3; '' + p.q + v"), std::string("53"));
  CHECK_EQ(ev(vm, u"Object.defineProperty({}, 'y', {get: 1})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Object.defineProperty({}, 'y', {get: function(){}, value: 1})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(1, 'y', {})"), std::string("THROW"));
}

// §12.9 : les attributs porteurs, maintenant ATTAQUABLES par defineProperty.
TEST(web_js_define_property_cannot_turn_a_load_bearing_property_into_an_accessor) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"Object.defineProperty(function(){}, 'prototype', {get: function(){}})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(function(a){}, 'length', {value: 3})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Object.defineProperty([], 'length', {get: function(){}})"), std::string("THROW"));
}

TEST(web_js_define_property_on_arrays_and_arguments) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = [1, 2, 3]; Object.defineProperty(a, 'length', {value: 1}); a.length + ',' + (1 in a)"), std::string("1,false"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(a, 'length', {writable: false}); a[5] = 1; '' + a.length + (5 in a)"), std::string("1false"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(a, 5, {value: 1})"), std::string("THROW"));
  CHECK_EQ(ev_err(vm, u"Object.defineProperty([], 'length', {value: -1})").rfind("RangeError", 0), 0u);
  CHECK_EQ(ev(vm, u"var b = [1, 2, 3]; Object.defineProperty(b, 1, {get: function(){ return 'g' }}); b[1] + b.length + b[2]"), std::string("g33"));
  CHECK_EQ(ev(vm, u"function f(a){ Object.defineProperty(arguments, 0, {value: 7}); return a } f(1)"), std::string("7"));
  CHECK_EQ(ev(vm, u"function g(a){ Object.defineProperty(arguments, 0, {get: function(){ return 9 }}); a = 3; return arguments[0] } g(1)"),
           std::string("9"));
  CHECK_EQ(ev(vm, u"var s = new String('ab'); Object.defineProperty(s, 0, {value: 'z'})"), std::string("THROW"));
}

// REVIEW FOCUS N° 4 : le descripteur est lu EN ENTIER avant la seule écriture.
TEST(web_js_define_property_reads_the_whole_descriptor_before_writing) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = {}; var r = 'aucune'; try { Object.defineProperty(o, 'x', { value: 1, get get(){ throw 'G' } }) }"
                  u" catch (e) { r = e } r + ',' + ('x' in o)"), std::string("G,false"));
  CHECK_EQ(ev(vm, u"var p = {}; try { Object.defineProperties(p, { a: {value: 1}, b: { get get(){ throw 1 } } }) } catch (e) {}"
                  u" 'a' in p"), std::string("false"));
  CHECK_EQ(ev(vm, u"var log = ''; Object.defineProperty({}, 'k', { get enumerable(){ log += 'e'; return 1 }, get configurable(){ log += 'c' },"
                  u" get value(){ log += 'v' }, get writable(){ log += 'w' } }); log"), std::string("ecvw"));   // l'ordre de §8.10.5
}

TEST(web_js_create_and_get_own_property_descriptor) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var p = {x: 1}; var o = Object.create(p, {y: {value: 2, enumerable: true}});"
                  u" '' + o.x + o.y + Object.keys(o)[0] + Object.keys(o).length + (Object.getPrototypeOf(o) === p)"),
           std::string("12y1true"));   // pas `+ Object.keys(o)` : un tableau en chaîne attend Array.prototype.toString (12c)
  CHECK_EQ(ev(vm, u"typeof Object.create(null).toString"), std::string("undefined"));
  CHECK_EQ(ev(vm, u"Object.create(1)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var d = Object.getOwnPropertyDescriptor([7], 0); '' + d.value + d.writable + d.configurable"), std::string("7truetrue"));
  CHECK_EQ(ev(vm, u"var log = ''; try { Object.getOwnPropertyDescriptor(1, { toString: function(){ log += 't' } }) } catch (e) {} log"),
           std::string(""));   // le type de O AVANT ToString(P)
  CHECK_EQ(ev(vm, u"({}).toLocaleString()"), std::string("[object Object]"));
}

// R5 / décision contestée n° 4 : un mutateur d'indice HÉRITÉ est appelé.
TEST(web_js_an_inherited_index_setter_is_called_by_an_array_write) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = ''; Object.defineProperty(Object.getPrototypeOf([]), '3', {set: function(v){ log += v }, configurable: true});"
                  u" var a = [0, 1, 2]; a[3] = 9; delete Object.getPrototypeOf([])[3]; log + a.length"), std::string("93"));
}

// Le report de vm.cpp:519-527 : une fonction globale qui « redéclare » une
// donnée HÉRITÉE non configurable devient une propriété propre CONFIGURABLE (§10.5 5.f).
TEST(web_js_a_global_function_over_an_inherited_non_configurable_is_a_put) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"Object.defineProperty(Object.prototype, 'kk', {value: 1, writable: true, enumerable: true, configurable: false}); 0") == "0");
  CHECK_EQ(ev(vm, u"function kk(){} Object.getOwnPropertyDescriptor(this, 'kk').configurable"), std::string("true"));
}

TEST(web_js_apply_reads_an_array_like_with_accessors_through_the_bootstrap) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(a, b){ return a + b } f.apply(null, { get length(){ return 2 }, 0: 1, get 1(){ return 2 } })"), std::string("3"));
  CHECK_EQ(ev(vm, u"var log = ''; f.apply(null, { get length(){ log += 'L'; return 1 }, get 0(){ log += '0'; return 1 } }); log"), std::string("L0"));
}
```

  Et dans `tests/test_web_js_string.cpp` :

```cpp
TEST(web_js_string_split_and_replace_with_a_string) {
  Heap h;
  Vm vm(h);
  // Un tableau n'est pas mis en chaîne ici (Array.prototype.toString arrive en 12c) : élément et longueur.
  CHECK_EQ(ev(vm, u"'a,b,,c'.split(',').length + '|' + 'abc'.split('').length + '|' + 'abc'.split().length + '|'"
                  u" + 'a,b'.split(',', 1)[0] + 'a,b'.split(',', 1).length"),
           std::string("4|3|1|a1"));
  CHECK_EQ(ev(vm, u"var log = ''; 'a,b'.split({ toString: function(){ log += 's'; return ',' } }, { valueOf: function(){ log += 'l'; return 2 } }); log"),
           std::string("ls"));   // §15.5.4.14 : limit AVANT separator
  CHECK_EQ(ev(vm, u"'aXbX'.replace('X', '-') + '|' + 'abc'.replace('b', '[$&$`$\\']') + '|' + 'a$b'.replace('$', '$$')"),
           std::string("a-bX|a[bac]c|a$b"));
  CHECK_EQ(ev(vm, u"'abc'.replace('b', function(m, p, s){ return m + p + s.length })"), std::string("ab13c"));
  CHECK_EQ(ev(vm, u"String.prototype.split.call(null)"), std::string("THROW"));
}
```

- [ ] **Step 2 : rouge.** **Step 3 : implémenter** (`%DefineOwn` est le gros morceau : écrire
  §8.12.9 étape par étape, avec ses dix rejets, et §15.4.5.1 pour `length`). **Step 4 : Release ET
  Debug, et la torture** : ajouter à `web_js_lib_boxes_survive_the_gc_torture` un `defineProperty`
  d'accesseur et un `Object.create` en boucle.
- [ ] **Step 5 : discrimination.** (a) Dans `lireDescripteur`, définir chaque champ dès qu'il est lu
  (un `%DefineOwn` par champ) : la Review Focus n° 4 rougit (`true` au lieu de `false`). (b) Retirer
  `has_index_keys` du chemin rapide de `SetElem` : « 93 » devient « 4 ». (c) Laisser `remonter` poser
  une liaison non configurable : `configurable` rend `false`. (d) Remplacer `%DenseAppend(a, …)` par
  `a[i] = …` dans l'aide d'`apply` : écrire un cas où `Array.prototype` porte un mutateur d'indice
  et montrer qu'il est alors appelé — le dire, et revenir à `%DenseAppend`.
- [ ] **Step 6 : vérifications** (noms neufs ; « aucun nom global » de 12a toujours vert).
- [ ] **Step 7 : commit** — `feat(js): defineProperty et ses freres en JavaScript, %DefineOwn, et les mutateurs d'indice herites`.

---
### Task 12c : `Array` — le constructeur en C++, et TOUT `Array.prototype` en JavaScript

**Pourquoi tout en JavaScript** (R5) : `push`, `pop`, `shift`, `unshift`, `slice`, `splice`,
`concat`, `reverse`, `indexOf`, `lastIndexOf` font des [[Get]]/[[Put]] GÉNÉRIQUES — un accesseur
d'indice, un mutateur hérité, la `length` d'un objet quelconque exécutent du code utilisateur. Par la
règle mécanique du §12.1, ils sont en JavaScript ; des intrinsèques de **chemin rapide dense**
rendent un échec quand le receveur n'est pas « dense simple », et le JS retombe sur l'algorithme de
la norme.

**« Dense simple »** (`tableau_dense_simple(Obj*)`, neuve, espace anonyme de
`natives_intrinsics.cpp`) : un `Arr`, extensible, `length_writable()`, `dense().size() == length()`,
`!has_index_keys()`, et CHAQUE objet de sa chaîne de prototypes sans clé d'indice
(`!has_index_keys()`, et partie dense vide s'il est un Arr). Les éléments de la partie dense sont
alors des données ordinaires par construction (gel, scellement et `defineProperty` sur un indice
dé-spécialisent : 11c, 12b).

**Files :** Modify `src/web/js/builtins_boot.cpp`, `src/web/js/native.hpp`,
`src/web/js/natives_intrinsics.cpp` (et `Array`, `Array.isArray` en natifs), `src/web/js/object.cpp`
(la réabsorption dans `put_index`) ; Create `tests/test_web_js_array.cpp`.

**Natifs** : `Array` (1, porteur `Global`, `definit` `ArrayCtor` ; ES5.1 §15.4.1-.2 — aucun JS : un
seul argument NOMBRE → `length` (RangeError si `ToUint32(n) != n`), sinon les éléments ;
`construire` identique ; `Array.prototype`/`constructor` par `kLiensDeConstructeurs`, 11b) ; `Array.isArray` (1, §15.4.3.2 : un `Arr`, `Array.prototype` compris).

**Intrinsèques de l'amorce** : `CanPut(o, k)` (ES5.1 §8.12.4, pur), `DeleteOrThrow(o, k)`
([[Delete]](k, true) : pur), `CreateDataIndex(a, i, v)` (§15.4.4 : les RÉSULTATS de `slice`,
`concat`, `map`, `filter`, `splice` se construisent par [[DefineOwnProperty]], jamais [[Put]] — aucun
mutateur hérité n'y tourne), `SetLengthInternal(a, n)`, `JoinStrings(parts, sep)` (linéaire,
`kMaxLength` → RangeError, `in.poll()`), `ClassString(o)` (le natif d'`Object.prototype.toString`,
appelable par l'amorce même si un script l'a remplacé) ; et les chemins rapides :
`ArrayPushDense(a, v)` (vrai : ajouté ; faux : non éligible), `ArrayPopDense(a)` (un objet
`[valeur]` ou `undefined` si non éligible), `ArrayShiftDense`, `ArrayUnshiftDense(a, args)`,
`ArraySliceDense(a, debut, fin)`, `ArraySpliceDense(a, debut, n, elements)`,
`ArrayReverseDense(a)`, `ArrayIndexOfDense(a, v, depuis, sens)` (rend −2 si non éligible),
`ArrayJoinPrimitives(a, sep)` (`undefined` si un élément est un objet : son `toString` est du JS).

**L'amorce — le patron, donné en entier sur `push`, `sort` et `join`** ; les autres (`pop`, `shift`,
`unshift`, `slice`, `splice`, `concat`, `reverse`, `indexOf`, `lastIndexOf`, `every`, `some`,
`forEach`, `map`, `filter`, `reduce`, `reduceRight`, `toString`, `toLocaleString`) suivent leur
algorithme ES5.1 §15.4.4.x **pas à pas**, avec `ecrire`/`supprimer` pour toute écriture sur `O` et
`%CreateDataIndex` pour tout résultat :

```js
  // [[Put]](k, v, true) : ES5.1 écrit avec Throw = true dans les intégrées. Le
  // non-strict de la machine IGNORERAIT un refus : on le teste d'abord (%CanPut,
  // pur), puis l'écriture -- qui peut appeler un mutateur. Rien ne tourne entre les deux.
  function ecrire(o, k, v) {
    if (!%CanPut(o, k)) %ThrowTypeError('écriture refusée : ' + %ToString(k));
    o[k] = v;
  }
  function supprimer(o, k) { %DeleteOrThrow(o, k); }

  // §15.4.4.7
  %Install('ArrayProto', 'push', function () {
    var O = %ToObject(this), n = arguments.length, i;
    if (n === 1 && %ArrayPushDense(O, arguments[0])) return O.length;   // le chemin rapide
    var len = %ToUint32(O.length);
    for (i = 0; i < n; i++) { ecrire(O, len, arguments[i]); len++; }
    ecrire(O, 'length', len);
    return len;
  }, 1);

  // §15.4.4.11 : un TRI FUSION ascendant (stable, O(n log n), aucune récursion),
  // les `undefined` puis les trous À LA FIN (étapes du SortCompare).
  function comparer(x, y, f) {
    if (f !== void 0) { var r = %ToNumber(%Call(f, void 0, x, y)); return r !== r ? 0 : r; }
    var xs = %ToString(x), ys = %ToString(y);
    return xs < ys ? -1 : (xs > ys ? 1 : 0);
  }
  %Install('ArrayProto', 'sort', function (comparefn) {
    var O = %ToObject(this), len = %ToUint32(O.length), i, k;
    if (comparefn !== void 0 && !%IsCallable(comparefn)) %ThrowTypeError('Array.prototype.sort : la comparaison doit être une fonction');
    var vals = [], tmp = [], indefinis = 0;
    for (i = 0; i < len; i++) {
      if (i in O) { var v = O[i]; if (v === void 0) indefinis++; else %DenseAppend(vals, v); }
    }
    var n = vals.length, larg, g, m, d, a, b, j, x;
    for (i = 0; i < n; i++) %DenseAppend(tmp, void 0);
    for (larg = 1; larg < n; larg *= 2) {
      for (g = 0; g < n; g += 2 * larg) {
        m = g + larg < n ? g + larg : n;
        d = g + 2 * larg < n ? g + 2 * larg : n;
        a = g; b = m; j = g;
        while (a < m && b < d) {
          if (comparer(vals[b], vals[a], comparefn) < 0) tmp[j++] = vals[b++];   // strict : STABLE
          else tmp[j++] = vals[a++];
        }
        while (a < m) tmp[j++] = vals[a++];
        while (b < d) tmp[j++] = vals[b++];
      }
      x = vals; vals = tmp; tmp = x;
    }
    for (i = 0; i < n; i++) ecrire(O, i, vals[i]);
    for (k = 0; k < indefinis; k++, i++) ecrire(O, i, void 0);
    for (; i < len; i++) if (i in O) supprimer(O, i);
    return O;
  }, 1);

  // §15.4.4.5. ⚠️ JAMAIS `r = r + sep + x` en boucle : chaque concaténation
  // recopie -- cent mille éléments feraient ~5·10⁹ unités copiées. Les morceaux
  // dans une liste, un seul assemblage linéaire (%JoinStrings).
  %Install('ArrayProto', 'join', function (separator) {
    var O = %ToObject(this), len = %ToUint32(O.length);
    var sep = separator === void 0 ? ',' : %ToString(separator);
    var rapide = %ArrayJoinPrimitives(O, sep);
    if (rapide !== void 0) return rapide;
    var morceaux = [];
    for (var i = 0; i < len; i++) {
      var e = O[i];
      %DenseAppend(morceaux, e === void 0 || e === null ? '' : %ToString(e));
    }
    return %JoinStrings(morceaux, sep);
  }, 1);
```

  (`vals[b]`, `tmp[j++] = …` écrivent dans la partie DENSE de listes internes pré-remplies : jamais
  de mutateur hérité. `i in O` et `O[i]` sont le [[HasProperty]] / [[Get]] de la norme : ils
  PEUVENT appeler du JS, c'est voulu.)

**La réabsorption** (report de la phase A, registre de la tâche 2) : `Arr::put_index`, quand un
ajout en queue atteint l'indice `dense().size()` et qu'une propriété ordinaire de DONNÉES
`kDefaultData` porte la clé décimale de cet indice, la REPREND dans la partie dense (`remove_own` +
`push_back`, en boucle), le tableau extensible. Tout ce qui alloue (la capacité de `dense_`) avant
le premier retrait.

- [ ] **Step 1 : les cas** (`tests/test_web_js_array.cpp`, même en-tête que `test_web_js_lib.cpp`) :

```cpp
TEST(web_js_array_constructor_and_is_array) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"new Array(3).length + ',' + Array(1, 2).length + ',' + Array('3').length + ',' + (0 in new Array(3))"),
           std::string("3,2,1,false"));
  CHECK_EQ(ev_err(vm, u"new Array(-1)").rfind("RangeError", 0), 0u);
  CHECK_EQ(ev(vm, u"Array.isArray([]) + ',' + Array.isArray(Array.prototype) + ',' + Array.isArray({length: 0})"), std::string("true,true,false"));
  // LE LIEN CONSTRUCTEUR <-> PROTOTYPE (kLiensDeConstructeurs, 11b).
  CHECK_EQ(ev(vm, u"var p = Array.prototype; Array.prototype = 1; '' + (Array.prototype === p) + (p.constructor === Array)"
                  u" + (p === Object.getPrototypeOf([]))"), std::string("truetruetrue"));
}

TEST(web_js_array_methods_follow_es51) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = [1, 2]; a.push(3, 4) + ',' + a.pop() + ',' + a.shift() + ',' + a.unshift(0) + ',' + a"), std::string("4,4,1,3,0,2,3"));
  CHECK_EQ(ev(vm, u"[1, 2, 3, 4].slice(1, -1) + '|' + [1, 2, 3].splice(1, 1, 'x', 'y') + '|' + [1].concat([2, [3]], 4).length"), std::string("2,3|2|4"));
  CHECK_EQ(ev(vm, u"[3, 1, 2].sort() + '|' + [10, 9, 1].sort() + '|' + [3, 1, 2].sort(function(a, b){ return b - a })"), std::string("1,2,3|1,10,9|3,2,1"));
  CHECK_EQ(ev(vm, u"var s = [1, void 0, , 0].sort(); s.length + ':' + s[0] + s[1] + (2 in s) + (3 in s)"), std::string("4:01truefalse"));
  CHECK_EQ(ev(vm, u"[null, void 0, 1].join() + '|' + [1, [2, 3]] + '|' + Array.prototype.join.call({length: 2, 0: 'a', 1: 'b'}, '-')"),
           std::string(",,1|1,2,3|a-b"));
  CHECK_EQ(ev(vm, u"[1, 2, 3].indexOf(2) + ',' + [1, 2, 1].lastIndexOf(1) + ',' + [NaN].indexOf(NaN)"), std::string("1,2,-1"));
  CHECK_EQ(ev(vm, u"var r = [1, , 3].map(function(x){ return x * 2 }); r.length + ',' + (1 in r) + ',' + r[2]"), std::string("3,false,6"));
  CHECK_EQ(ev(vm, u"[1, 2, 3].filter(function(x){ return x & 1 }) + '|' + [1, 2, 3].reduce(function(a, b){ return a + b })"), std::string("1,3|6"));
  CHECK_EQ(ev(vm, u"[].reduce(function(){})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var s = ''; [1, 2, 3].forEach(function(x, i, o){ s += x; if (i === 0) delete o[1] }); s"), std::string("13"));
  CHECK_EQ(ev(vm, u"[1, 2].every(function(x){ return x > 0 }) + ',' + [1, 2].some(function(x){ return x > 1 })"), std::string("true,true"));
  CHECK_EQ(ev(vm, u"[1, 2, 3].reverse() + ''"), std::string("3,2,1"));
  CHECK_EQ(ev(vm, u"var o = {length: 1, 0: 'a'}; Array.prototype.push.call(o, 'b'); o.length + o[1]"), std::string("2b"));
}

// REVIEW FOCUS N° 2 : gelé -> TypeError sans rien écrire ; un mutateur d'indice
// HÉRITÉ est appelé ; un accesseur PROPRE est lu. Le chemin rapide ne les prend pas.
TEST(web_js_array_push_on_a_frozen_or_accessor_array_takes_the_generic_path) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = [1, 2]; Object.freeze(a); var r; try { a.push(3) } catch (e) { r = e instanceof TypeError } '' + r + a.length"),
           std::string("true2"));
  CHECK_EQ(ev(vm, u"var log = ''; Object.defineProperty(Array.prototype, '2', { set: function(v){ log += 's' + v }, configurable: true });"
                  u" var b = [0, 1]; var n = b.push(9); delete Array.prototype[2]; log + n + b.length + (2 in b)"), std::string("s933false"));
  CHECK_EQ(ev(vm, u"var c = [0, 1, 2, 3]; Object.defineProperty(c, 1, { get: function(){ return 'g' }, configurable: true });"
                  u" c.pop() + ',' + c.length + ',' + c[1] + ',' + c.indexOf('g')"), std::string("3,3,g,1"));
}

TEST(web_js_array_join_is_linear) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = []; for (var i = 0; i < 100000; i++) a[i] = 'x'; a.join('').length"), std::string("100000"));
  CHECK_EQ(ev(vm, u"var b = []; for (var i = 0; i < 20000; i++) b[i] = { toString: function(){ return 'y' } }; b.join('').length"),
           std::string("20000"));
}

TEST(web_js_array_a_sparse_tail_is_reabsorbed_into_the_dense_part) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var a = []; a[2] = 'c'; a[1] = 'b'; a[0] = 'a'; a.length") == "3");
  Obj* g = vm.global();
  const Property* p = g->find_own(h.intern(u"a"));
  REQUIRE(p != nullptr && p->value.as_obj()->cell_kind() == CellKind::Arr);
  CHECK_EQ(static_cast<Arr*>(p->value.as_obj())->dense().size(), size_t{3});
}

TEST(web_js_array_methods_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = []; for (var i = 0; i < 30; i++) a.push({ v: [30 - i] });"
                  u" a.sort(function(x, y){ return x.v[0] - y.v[0] }).map(function(o){ return o.v[0] }).slice(0, 3).join('-')"),
           std::string("1-2-3"));
}
```

- [ ] **Step 2 : rouge.** **Step 3 : implémenter.** **Step 4 : Release ET Debug, et la torture.**
  Rapporter la durée de `web_js_array_join_is_linear` en Release et en Debug.
- [ ] **Step 5 : discrimination.** (a) Retirer le test de la chaîne de prototypes de
  `tableau_dense_simple` : « s933false » rougit (le chemin rapide n'appelle pas le mutateur). (b)
  Retirer `length_writable()`/`extensible()` de `tableau_dense_simple` : le cas gelé écrit. (c) Dans
  `sort`, `<= 0` au lieu de `< 0` : écrire un cas de stabilité (`[{k:1,i:0},{k:1,i:1}]` comparés sur
  `k`) qui rougit — l'ajouter au Step 1 s'il manque. (d) `join` par concaténation : le cas linéaire
  dépasse son délai Debug — le dire. (e) Retirer la réabsorption : le cas C++ rougit.
- [ ] **Step 6 : vérifications** (« aucun nom global » de 12a vert ; noms neufs).
- [ ] **Step 7 : commit** — `feat(js): Array.prototype en JavaScript avec ses chemins rapides denses, et la reabsorption`.

---

### Task 13 : `JSON` (§12.5)

**Files :** Create `src/web/js/natives_json.cpp`, `tests/test_web_js_json.cpp` ; Modify
`builtins_boot.cpp`, `native.hpp`, `vm.cpp` (le global `JSON` : une Box de classe `Json`).

**`JSON.parse`** = un habillage JS : `%JsonParse(texte)` (natif C++, arg `ToString`) puis, si un
réviseur est une fonction, la marche **Walk** de §15.12.2 en JS (récursive en JS : bornée par
`kMaxNestingDepth`, puisque l'analyse l'est ; ce sont des trames de la machine, pas de la pile C++).
`%JsonParse` : grammaire **stricte** de §15.12.1 (ni commentaire, ni virgule finale, ni `NaN`, ni
quote simple, ni `\x`) ; **ITÉRATIF** (une pile explicite de conteneurs ouverts, jamais la
récursion) ; profondeur > `kMaxNestingDepth` → **SyntaxError** nommée ; `in.poll()` toutes les
1 024 unités ; il n'alloue QUE des objets neufs (rejouable sans réserve) ; un objet en cours de
construction n'est tenu que par la pile C++ du natif — **sûr** : aucune collecte dans une
instruction (§9.2). Une clé `__proto__` est une propriété ordinaire (§20.3). Clés en double : la
dernière gagne.

**`JSON.stringify`** = JS (§15.12.3 : `Str`, `JO`, `JA`, `toJSON`, le remplaçant fonction ou liste,
`space` nombre ou chaîne tronqué à 10) ; la citation d'une chaîne (`Quote`) est un natif,
`%JsonQuote(s)` (`in.poll()`, `kMaxLength` → RangeError ; un substitut ISOLÉ s'écrit **échappé**,
`\ud800` en minuscules). ⚠️ **Ruling du contrôleur (29 octobre 2026)** : ES5.1 §15.12.3 `Quote`
n'échappe que `"`, `\` et les unités < U+0020 — la phrase du §12.5 « comme ES5.1 l'exige » est une
**attribution fausse**. Le comportement voulu par la spec (l'échappement) est celui d'ES2019
(« JSON.stringify bien formé »), que tous les navigateurs actuels appliquent, et qui garde la
sortie convertible en UTF-8 sans perte au pont. **Retenu : échapper**, avec un commentaire sur
place qui le dit écart DÉLIBÉRÉ à ES5.1 aligné sur les navigateurs ; 17b corrige l'attribution du
§12.5 et ajoute la ligne au §20.1. Cas : `JSON.stringify('\uD800')` rend `'"\\ud800"'`, et une
paire valide `'\uD83D\uDE00'` s'écrit telle quelle. La **détection de cycle** : une pile `stack` (liste interne de l'amorce, recherche
linéaire), un objet déjà présent → **TypeError** (étape 1 de `JO`/`JA`). Les morceaux s'assemblent
par `%JoinStrings` (jamais par concaténation en boucle : 12c).

- [ ] **Step 1 : les cas** :

```cpp
TEST(web_js_json_parse_is_strict_and_iterative) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = JSON.parse('{\"a\": [1, 2.5e1, true, null, \"\\\\u00e9\"]}'); o.a[1] + o.a[4] + o.a.length"), std::string("25é5"));
  CHECK_EQ(ev(vm, u"JSON.parse('[1,]')"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"JSON.parse(\"{'a': 1}\")"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"JSON.parse('NaN')"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"JSON.parse('\"\\\\x41\"')"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"JSON.parse(' 7 ')"), std::string("7"));
  CHECK_EQ(ev(vm, u"JSON.parse('{\"a\":1,\"a\":2}').a"), std::string("2"));
  CHECK_EQ(ev(vm, u"JSON.parse('[1,[2]]', function(k, v){ return typeof v === 'number' ? v * 10 : v })[1][0]"), std::string("20"));
}

// REVIEW FOCUS N° 3 (premier volet) : 100 000 `[` -> SyntaxError NOMMÉE, jamais
// un SIGSEGV -- y compris sous ASan Debug.
TEST(web_js_json_parse_of_100000_open_brackets_is_a_named_syntax_error) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var s = '['; while (s.length < 100000) s += s; s.length >= 100000") == "true");
  const std::string e = ev_err(vm, u"JSON.parse(s)");
  CHECK_EQ(e.rfind("SyntaxError", 0), 0u);
  CHECK(e.find("256") != std::string::npos);   // la borne est NOMMÉE (kMaxNestingDepth)
}

// REVIEW FOCUS N° 3 (second volet) : un cycle -> TypeError, jamais une boucle.
TEST(web_js_json_stringify_detects_cycles_and_follows_es51) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"var o = {}; o.o = o; JSON.stringify(o)").rfind("TypeError", 0), 0u);
  CHECK_EQ(ev_err(vm, u"var a = []; a[0] = [a]; JSON.stringify(a)").rfind("TypeError", 0), 0u);
  CHECK_EQ(ev(vm, u"JSON.stringify({a: [1, 'x', null, void 0, function(){}], b: void 0, c: new Number(3)})"),
           std::string("{\"a\":[1,\"x\",null,null,null],\"c\":3}"));
  CHECK_EQ(ev(vm, u"JSON.stringify('\"\\\\\\n\\u0001')"), std::string("\"\\\"\\\\\\n\\u0001\""));
  CHECK_EQ(ev(vm, u"JSON.stringify({a: 1, b: [2]}, null, 2)"), std::string("{\n  \"a\": 1,\n  \"b\": [\n    2\n  ]\n}"));
  CHECK_EQ(ev(vm, u"JSON.stringify({a: 1, b: 2}, ['b'])"), std::string("{\"b\":2}"));
  CHECK_EQ(ev(vm, u"JSON.stringify({ toJSON: function(){ return 5 } }) + JSON.stringify(NaN) + JSON.stringify(void 0)"),
           std::string("5nullundefined"));
  CHECK_EQ(ev(vm, u"var x = {}; JSON.stringify([x, x])"), std::string("[{},{}]"));   // partagé n'est PAS cyclique
}

// RULING DU CONTRÔLEUR (29 octobre) : un substitut ISOLÉ s'écrit échappé (ES2019,
// les navigateurs) ; une PAIRE valide s'écrit telle quelle. Mesuré par longueurs
// pour ne pas dépendre des niveaux d'échappement : `"\ud800"` = 8 unités.
TEST(web_js_json_stringify_escapes_a_lone_surrogate_and_keeps_a_pair) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var s = JSON.stringify('\\uD800'); s.length + s.charAt(1) + s.charAt(2) + s.charAt(3)"),
           std::string("8\\ud"));
  CHECK_EQ(ev(vm, u"JSON.stringify('a\\uDC00b').length"), std::string("10"));
  CHECK_EQ(ev(vm, u"JSON.stringify('\\uD83D\\uDE00').length"), std::string("4"));
}

TEST(web_js_json_survives_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var t = JSON.stringify({a: [1, {b: 'c'}], d: 'e'}); JSON.stringify(JSON.parse(t)) === t"), std::string("true"));
}
```

  (Les cas qui doublent un `\\` passent par DEUX niveaux d'échappement — C++ puis JS : vérifier
  chaque littéral au rouge, et corriger le CHECK si le plan s'est trompé de niveau.)
- [ ] **Step 2 : rouge.** **Step 3 : implémenter.** **Step 4 : Release ET Debug.**
- [ ] **Step 5 : discrimination.** (a) Analyser les tableaux par récursion C++ : le cas des 100 000
  `[` doit planter sous ASan Debug (SIGSEGV) — le dire, puis revenir à la pile explicite. (b) Retirer
  la pile `stack` de `JO`/`JA` : le cas du cycle dépasse son délai ou épuise la pile de la machine
  (RangeError au lieu de TypeError) — le dire. (c) Accepter la virgule finale : `[1,]` rougit.
- [ ] **Step 6 : vérifications.** **Step 7 : commit** — `feat(js): JSON, l'analyse stricte iterative et la serialisation en JavaScript`.

---
### Task 14 : `Date`, `ScriptClock`, `RandomSource`, `Math.random`, et `TzGuard` partagé

**Pourquoi** (§12.6, §12.7, §23.5 ; D.2 M21) : deux coutures, chacune avec UNE implémentation de
production (le défaut, statique locale de fonction) et UNE dans `tests/`, et **un cas qui assère que
le défaut est l'implémentation réelle**. En phase B, `PageBindings` n'existe pas (R4) : la `Vm`
reçoit les coutures par `VmCoutures`, et `PageBindings` les fournira en phase C.

**Files :** Create `src/web/js/clock.hpp/.cpp`, `src/web/js/random.hpp/.cpp`,
`src/web/js/natives_date.cpp`, `tests/tz_guard.hpp`, `tests/test_web_js_date.cpp` ; Modify
`src/web/js/vm.hpp/.cpp`, `native.hpp`, `builtins_boot.cpp` (`Date.prototype.toJSON` en JS — D.2
m23), `object.hpp/.cpp` (`Box::set_primitive_value`), `tests/test_golden.cpp` et
`tests/test_session.cpp` (leurs deux `TzGuard` remplacés par l'en-tête partagé).

```cpp
// src/web/js/clock.hpp -- L'HEURE DES SCRIPTS (§12.6). ⚠️ PAS `sshos::Platform`
// (common/platform.hpp) : elle porte aussi read_file(), et l'injecter donnerait au
// moteur JavaScript une capacité de lecture de fichiers. ⚠️ `ScriptClock` et non
// `Clock` (décision contestée n° 3 : FrameClock::Clock existe, src/daemon/daemon.cpp:167).
#pragma once
#include <cstdint>

namespace sshos::web::js {

struct ScriptClock {
  virtual ~ScriptClock() = default;
  [[nodiscard]] virtual int64_t now_ms_utc() const = 0;
  // Le décalage LOCAL à l'instant UTC t (minutes, Est positif : UTC−4 -> −240).
  [[nodiscard]] virtual int32_t utc_offset_minutes(int64_t t_ms) const = 0;
};

// system_clock + localtime_r (tm_gmtoff). Sans /etc/localtime : décalage nul,
// getTimezoneOffset() rend 0 -- observable, pas silencieux.
struct RealScriptClock final : ScriptClock {
  [[nodiscard]] int64_t now_ms_utc() const override;
  [[nodiscard]] int32_t utc_offset_minutes(int64_t t_ms) const override;
};

// LE DÉFAUT : une STATIQUE LOCALE de fonction, jamais une globale (§3.3).
[[nodiscard]] const ScriptClock& real_clock();

}  // namespace sshos::web::js
```

```cpp
// src/web/js/random.hpp -- LA COUTURE D'ALÉA (§12.7) : une graine PAR Vm, puis un
// générateur déterministe. ⚠️ Couture DANGEREUSE : la réelle est le DÉFAUT, la
// déterministe n'existe que dans tests/, et un cas assère le défaut.
#pragma once
#include <cstdint>

namespace sshos::web::js {

struct RandomSource {
  virtual ~RandomSource() = default;
  [[nodiscard]] virtual uint64_t seed() = 0;
};
struct KernelRandom final : RandomSource {   // getrandom(2)
  [[nodiscard]] uint64_t seed() override;
};
[[nodiscard]] RandomSource& kernel_random();   // statique LOCALE de fonction

}  // namespace sshos::web::js
```

```cpp
// vm.hpp -- avant la classe Vm. ⚠️ `LogRing` n'existe qu'à la tâche 15 : une
// DÉCLARATION ANTICIPÉE suffit au champ, qui est un POINTEUR (aucun include de
// log_ring.hpp ici ; la tâche 15 l'ajoutera pour l'anneau propre de la Vm).
class LogRing;

// LES COUTURES DE LA Vm (R4). nullptr -> le défaut réel (real_clock(),
// kernel_random(), un anneau propre à la Vm -- tâche 15). En phase C,
// PageBindings les fournit.
struct VmCoutures {
  const ScriptClock* horloge = nullptr;
  RandomSource* alea = nullptr;
  LogRing* journal = nullptr;      // tâche 15
};
// Les deux constructeurs gagnent `VmCoutures c = {}` EN DERNIER (les appelants
// existants compilent inchangés) :
  explicit Vm(Heap& h, VmCoutures c = {});
  Vm(Heap& h, Chunk* amorce, VmCoutures c = {});
// public :
  [[nodiscard]] const ScriptClock& script_clock() const { return *horloge_; }   // ⚠️ pas `horloge()` : 46 occurrences hors de web/js
  // Math.random : la graine est tirée UNE fois, au PREMIER appel (pas d'appel
  // système pour une Vm qui ne tire jamais) ; xorshift128+ ; (x >> 11) · 2^-53.
  [[nodiscard]] double tirer_aleatoire();
  [[nodiscard]] const ScriptClock* clock_for_tests() const { return horloge_; }
  [[nodiscard]] const RandomSource* random_source_for_tests() const { return alea_; }
```

```cpp
// tests/tz_guard.hpp -- FIGER LE FUSEAU le temps d'un scénario. LA copie
// partagée (§12.6 : « le partager, pas en écrire une troisième ») : celles de
// test_golden.cpp:69 et test_session.cpp:122 y sont fondues -- garder le
// commentaire de test_session.cpp sur tzset(), qui est le piège.
#pragma once
#include <cstdlib>
#include <ctime>
#include <string>

class TzGuard {
 public:
  explicit TzGuard(const char* zone) {
    const char* prev = std::getenv("TZ");
    had_tz_ = prev != nullptr;
    if (had_tz_) prev_value_ = prev;
    ::setenv("TZ", zone, 1);
    ::tzset();   // ⚠️ la glibc ne relit TZ qu'à la première utilisation sans lui
  }
  ~TzGuard() {
    if (had_tz_) ::setenv("TZ", prev_value_.c_str(), 1);
    else ::unsetenv("TZ");
    ::tzset();
  }
  TzGuard(const TzGuard&) = delete;
  TzGuard& operator=(const TzGuard&) = delete;
 private:
  bool had_tz_ = false;
  std::string prev_value_;
};
```

  (Les deux copies existantes divergent déjà (§12.6) : comparer, et garder la plus complète ; le
  dire au rapport.)

**`Date`** (ES5.1 §15.9) : une Box de classe `Date`, primitive = la valeur temporelle (`NaN` :
invalide). Les formules de §15.9.1 (Day, TimeWithinDay, DaysInYear, MonthFromTime, DateFromTime,
WeekDay, MakeTime, MakeDay, MakeDate, TimeClip) **à la lettre**, en `double`. Heure locale :
`LocalTime(t) = t + off(t)·60 000` ; `UTC(t) = t − off(t − off(t)·60 000)·60 000` (l'inverse
approché de §15.9.1.9, avec un décalage indexé par l'instant UTC). Natifs : le constructeur
(`Date()` comme fonction → la chaîne de maintenant ; `new Date()`, `new Date(v)`, `new Date(y, m[,
d, h, mi, s, ms])` : arguments `ToNumber`, 7 au plus ; une chaîne → `parse`), `Date.parse`,
`Date.UTC`, `Date.now` (ES5.1 §15.9.4.4), et `Date.prototype.*` : les accesseurs `get*`/`getUTC*`,
`getTime`, `valueOf`, `getTimezoneOffset`, les mutateurs `set*`/`setUTC*` (**Verif `Date` AVANT les
arguments** : §15.9.5.x, étape 1 « Let t be this time value »), `toString`, `toDateString`,
`toTimeString`, `toLocale*` (alias), `toUTCString`, `toISOString` (RangeError sur une date
invalide). `toJSON` **en JavaScript** (D.2 m23 : il lit et APPELLE `this.toISOString`).
`Date.parse` : le format de §15.9.1.15 ; ⚠️ **AFFINEMENT de la spec** (§12.6 dit « les autres formats
rendent `NaN` ») : ES5.1 §15.9.4.2 demande que `Date.parse(x.toString())` et
`Date.parse(x.toUTCString())` rendent `x.valueOf()` (millisecondes nulles) — les DEUX formats que ce
moteur produit sont donc aussi relus ; tout autre format → `NaN`. Formats retenus (ceux des
navigateurs) : `toString` → `"Thu Oct 29 2026 14:03:00 GMT-0400"`, `toUTCString` →
`"Thu, 29 Oct 2026 18:03:00 GMT"`.

**`Date.prototype`** (ES5.1 §15.9.5 : « itself a Date object … whose [[PrimitiveValue]] is NaN ») :
une `Box(Date, NaN)` de prototype `object_proto`, créée par le constructeur de la Vm et rangée dans
`porteurs_[DateProto]` **avant** `installer_natifs()` (11b) ; la ligne `Date` (porteur `Global`,
`definit` `DateCtor`) reçoit `prototype`/`constructor` par `kLiensDeConstructeurs` (11b).

**Le mutateur neuf** (`object.hpp`, `Box`, partie publique) — les `set*` de `Date` écrivent sur un
objet PRÉEXISTANT, donc par un mutateur qui compte l'époque (R6, comme ceux de 11b) :

```cpp
  // LA VALEUR PRIMITIVE d'une Box (Date.prototype.set*, ES5.1 §15.9.5.27-.41).
  // Appelle Heap::note_write(this) : l'époque Debug la compte (R6). Un natif
  // l'appelle APRÈS toutes ses allocations (allouer d'abord, écrire ensuite).
  void set_primitive_value(Value v);   // object.cpp : Heap::note_write(this); prim_ = v;
```

  (Défini dans `object.cpp`, comme les autres mutateurs : `object.hpp` n'inclut pas `heap.hpp`.)

**`Math.random`** (§15.8.2.14) : `vm.tirer_aleatoire()`.

- [ ] **Step 1 : les cas** (`tests/test_web_js_date.cpp`) :

```cpp
// DATE ET LES DEUX COUTURES (tâche 14 de la phase B, §12.6, §12.7, §23.5).
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"
#include "tz_guard.hpp"

using namespace sshos::web;
using namespace sshos::web::js;
using jstest::ev;

namespace {
// LES IMPLÉMENTATIONS DÉTERMINISTES : ICI SEULEMENT (§12.6, le patron de GoldenPlatform).
struct HorlogeFixe final : ScriptClock {
  int64_t t = 0;
  int32_t decalage = 0;
  [[nodiscard]] int64_t now_ms_utc() const override { return t; }
  [[nodiscard]] int32_t utc_offset_minutes(int64_t) const override { return decalage; }
};
struct AleaFixe final : RandomSource {
  [[nodiscard]] uint64_t seed() override { return 42; }
};
}  // namespace

TEST(web_js_the_default_clock_is_the_real_one) {
  Heap h;
  Vm vm(h);
  CHECK(vm.clock_for_tests() == &real_clock());
  CHECK(dynamic_cast<const RealScriptClock*>(&real_clock()) != nullptr);
}

TEST(web_js_the_default_random_source_is_the_kernel_one) {
  Heap h;
  Vm vm(h);
  CHECK(vm.random_source_for_tests() == &kernel_random());
  CHECK(dynamic_cast<KernelRandom*>(&kernel_random()) != nullptr);
}

TEST(web_js_date_reads_an_injected_clock_and_offset) {
  HorlogeFixe c;
  c.t = 1793296980000;          // 2026-10-29T18:03:00Z
  c.decalage = -240;
  Heap h;
  Vm vm(h, VmCoutures{&c, nullptr, nullptr});
  CHECK_EQ(ev(vm, u"var d = new Date(); '' + d.getHours() + ':' + d.getMinutes() + ',' + d.getUTCHours() + ',' + d.getTimezoneOffset()"),
           std::string("14:3,18,240"));
  CHECK_EQ(ev(vm, u"new Date().toISOString()"), std::string("2026-10-29T18:03:00.000Z"));
  CHECK_EQ(ev(vm, u"String(new Date())"), std::string("Thu Oct 29 2026 14:03:00 GMT-0400"));
  CHECK_EQ(ev(vm, u"var x = new Date(); Date.parse(x.toString()) === x.valueOf() && Date.parse(x.toUTCString()) === x.valueOf()"),
           std::string("true"));
  CHECK_EQ(ev(vm, u"Date.now()"), std::string("1793296980000"));
}

TEST(web_js_date_follows_15_9_1) {
  Heap h;
  Vm vm(h);
  TzGuard tz("UTC");
  CHECK_EQ(ev(vm, u"Date.UTC(2000, 1, 29)"), std::string("951782400000"));
  CHECK_EQ(ev(vm, u"new Date(Date.UTC(1969, 11, 31, 23, 59, 59, 999)).getUTCFullYear()"), std::string("1969"));
  CHECK_EQ(ev(vm, u"isNaN(new Date(8.64e15 + 1).getTime()) + ',' + isNaN(Date.parse('29/10/2026'))"), std::string("true,true"));
  CHECK_EQ(ev(vm, u"Date.parse('2026-10-29T18:03:00Z') + ',' + Date.parse('2026-10-29')"), std::string("1793296980000,1793232000000"));
  CHECK_EQ(ev(vm, u"var d = new Date(0); d.setUTCMonth(13); d.getUTCFullYear() + '-' + d.getUTCMonth()"), std::string("1971-1"));
  CHECK_EQ(ev(vm, u"new Date(NaN).toISOString()"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"JSON.stringify(new Date(0))"), std::string("\"1970-01-01T00:00:00.000Z\""));
  CHECK_EQ(ev(vm, u"Date.prototype.toJSON.call({ toISOString: function(){ return 'i' } })"), std::string("i"));   // D.2 m23
  CHECK_EQ(ev(vm, u"var log = ''; try { Date.prototype.setHours.call({}, { valueOf: function(){ log += 'v' } }) } catch (e) {} log"),
           std::string(""));   // Verif AVANT l'argument
  // LE LIEN CONSTRUCTEUR <-> PROTOTYPE (kLiensDeConstructeurs, 11b) ; Date.prototype est une Date NaN.
  CHECK_EQ(ev(vm, u"var p = Date.prototype; Date.prototype = 1; '' + (Date.prototype === p) + (p.constructor === Date)"
                  u" + isNaN(p.getTime())"), std::string("truetruetrue"));
}

#ifndef NDEBUG
// R6 : le mutateur neuf compte l'époque Debug, comme ceux de 11b (le patron de
// web_js_lib_the_debug_write_epoch_counts_only_preexisting_objects).
TEST(web_js_date_set_primitive_value_counts_the_write_epoch) {
  Heap h;
  Box* d = h.new_box(nullptr, Value::number(0), BoxClass::Date);
  REQUIRE(d != nullptr);
  Heap::mark_instruction_start();
  const uint64_t e0 = Heap::write_epoch();
  d->set_primitive_value(Value::number(1));
  CHECK_EQ(Heap::write_epoch(), e0 + 1);
}
#endif

TEST(web_js_math_random_is_seeded_once_and_reproducible) {
  AleaFixe a, b;
  Heap h1, h2;
  Vm v1(h1, VmCoutures{nullptr, &a, nullptr}), v2(h2, VmCoutures{nullptr, &b, nullptr});
  const std::string s1 = ev(v1, u"var s = ''; for (var i = 0; i < 5; i++) s += Math.random() + ','; s");
  CHECK_EQ(s1, ev(v2, u"var s = ''; for (var i = 0; i < 5; i++) s += Math.random() + ','; s"));
  CHECK_EQ(ev(v1, u"var ok = true; for (var i = 0; i < 1000; i++) { var r = Math.random(); if (!(r >= 0 && r < 1)) ok = false } ok"),
           std::string("true"));
}
```

  (Valeurs temporelles MESURÉES à l'écriture du plan : `date -u -d '2026-10-29T18:03:00Z' +%s` →
  1793296980 ; `date -u -d '2026-10-29' +%s` → 1793232000 ; le 29 octobre 2026 est un jeudi. `isNaN`
  et `JSON` : livrés en 11f et 13.)
- [ ] **Step 2 : rouge.** **Step 3 : implémenter.** **Step 4 : Release ET Debug ; la suite ENTIÈRE**
  (`test_golden` et `test_session` utilisent désormais `tests/tz_guard.hpp`).
- [ ] **Step 5 : discrimination.** (a) Construire la Vm sans lire `VmCoutures::horloge` (toujours
  `real_clock()`) : le cas d'horloge injectée rougit. (b) Faire de `real_clock()` une globale :
  `nm … clock.cpp.o | grep _GLOBAL__sub_I_` doit rendre une ligne — le montrer, puis revenir. (c)
  Retirer `tzset()` de `TzGuard` : un cas de `test_golden` doit rougir hors du fuseau de Toronto —
  le dire s'il ne rougit pas (et pourquoi). (d) Retirer `Heap::note_write` de
  `set_primitive_value` : `web_js_date_set_primitive_value_counts_the_write_epoch` rougit (Debug).
- [ ] **Step 6 : vérifications.** `grep -rn "class TzGuard" tests/` → `tests/tz_guard.hpp` SEUL ;
  noms neufs (`ScriptClock`, `RealScriptClock`, `real_clock`, `RandomSource`, `KernelRandom`,
  `kernel_random`, `VmCoutures`, `tirer_aleatoire`, `clock_for_tests`, `random_source_for_tests`,
  `set_primitive_value`) → 0 ; `grep -nE '(->|\.)value *=|(->|\.)flags *=|dense\(\)\[[^]]*\] *='
  src/web/js/natives_*.cpp` → rien (les `set*` passent par `set_primitive_value`).
- [ ] **Step 7 : commit** — `feat(js): Date, les coutures d'horloge et d'alea, et TzGuard partage`.

---

### Task 15 : `console` et son anneau

**Pourquoi** (§12.8) : sans la borne, une boucle qui journalise détruit le mode lecture. En phase B
l'anneau vit dans `web/js` (R4) ; en phase C, `PageBindings` le possède et **réexporte**
`kMaxLogLines`/`kMaxLogLineBytes` (le §16.1 les nomme `PageBindings::` : la phase C écrira
`static constexpr size_t kMaxLogLines = js::LogRing::kMaxLogLines;`).

**Files :** Create `src/web/js/log_ring.hpp/.cpp`, `src/web/js/natives_console.cpp` ; Modify
`native.hpp`, `vm.hpp/.cpp` (`VmCoutures::journal`, un anneau PROPRE par défaut, le global
`console`) ; Test `tests/test_web_js_lib.cpp`.

```cpp
// src/web/js/log_ring.hpp -- L'ANNEAU BORNÉ DE console (§12.8). HERMÉTIQUE : rien
// de web/ ; c'est la phase C qui le vide vers le Journal (take_lines -> une
// virtuelle sur Page -> RendererCore).
#pragma once
#include <cstddef>
#include <cstdint>   // uint8_t de LogLevel : sans lui, l'en-tête seul ne compile pas
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace sshos::web::js {

enum class LogLevel : uint8_t { Log, Info, Warn, Error };

class LogRing {
 public:
  // ⚠️ NON MESURÉES (§16.1). La 257e ligne chasse la 1re ; une ligne au-delà de
  // 4 096 OCTETS UTF-8 (un substitut isolé compte 3, comme U+FFFD) est tronquée
  // sur une frontière de point de code et finit par « … » (3 octets, DANS la borne).
  static constexpr size_t kMaxLogLines = 256;
  static constexpr size_t kMaxLogLineBytes = 4096;

  struct Line { LogLevel level; std::u16string text; };

  void push(LogLevel level, std::u16string_view text);
  // ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est le pont (phase C,
  // PageBindings -> la virtuelle de journal de Page) ; retirer cette mention à
  // son arrivée. D'ici là, seuls les tests la lisent.
  [[nodiscard]] std::vector<Line> take_lines();
  // Les lignes CHASSÉES (pas les tronquées) depuis la construction.
  [[nodiscard]] size_t dropped_for_tests() const { return chassees_; }

 private:
  std::deque<Line> lignes_;
  size_t chassees_ = 0;
};

}  // namespace sshos::web::js
```

**Natifs** : `console.log`, `info`, `warn`, `error` (porteur `Console`, arité 0, **reste
`ToString`** : chaque argument converti par le répartiteur — un `toString` d'utilisateur tourne,
par trame —, `undefined` écrit « undefined » par le natif, les morceaux joints par une espace).
`console` est un objet ORDINAIRE du global (`kWritable | kConfigurable`, non énumérable), rangé
dans `porteurs_[Console]` **avant** `installer_natifs()` (11b). La Vm expose
`[[nodiscard]] LogRing& log_ring()` (⚠️ pas `journal()` : 37 occurrences hors de web/js), avec sa
mention dans `vm.hpp` :

```cpp
  // L'ANNEAU DE console : celui de VmCoutures::journal, sinon le propre de la Vm.
  // ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est PageBindings (phase C),
  // qui videra l'anneau vers le Journal ; retirer cette mention à son arrivée.
  // D'ici là, seuls les tests la lisent.
  [[nodiscard]] LogRing& log_ring();
```

  (`vm.hpp` inclut désormais `web/js/log_ring.hpp` pour l'anneau PROPRE de la Vm, tenu par
  valeur ; la déclaration anticipée `class LogRing;` de la tâche 14 devient alors superflue —
  la retirer.)

- [ ] **Step 1 : les cas** :

```cpp
TEST(web_js_console_writes_to_a_bounded_ring) {
  Heap h;
  LogRing anneau;
  Vm vm(h, VmCoutures{nullptr, nullptr, &anneau});
  REQUIRE(ev(vm, u"console.log('a', 1, null, void 0, { toString: function(){ return 'o' } }); console.warn('w'); 0") == "0");
  std::vector<LogRing::Line> l = anneau.take_lines();
  REQUIRE(l.size() == 2);
  CHECK(l[0].text == u"a 1 null undefined o" && l[0].level == LogLevel::Log);
  CHECK(l[1].level == LogLevel::Warn);
  REQUIRE(ev(vm, u"for (var i = 0; i < 1000; i++) console.log(i); 0") == "0");
  l = anneau.take_lines();
  CHECK_EQ(l.size(), LogRing::kMaxLogLines);
  CHECK(l.front().text == u"744" && l.back().text == u"999");   // la 257e chasse la 1re
  CHECK_EQ(anneau.dropped_for_tests(), size_t{1000 - 256});
  REQUIRE(ev(vm, u"var s = 'é'; while (s.length < 5000) s += s; console.log(s); 0") == "0");
  l = anneau.take_lines();
  REQUIRE(l.size() == 1);
  CHECK(l[0].text.size() <= LogRing::kMaxLogLineBytes / 2 + 1);   // é = 2 octets UTF-8
  CHECK(l[0].text.back() == u'…');
}

TEST(web_js_console_defaults_to_the_vm_own_ring) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"console.log('x'); 0") == "0");
  CHECK_EQ(vm.log_ring().take_lines().size(), size_t{1});
}
```

- [ ] **Steps 2-4 : rouge, implémenter, Release ET Debug.**
- [ ] **Step 5 : discrimination.** (a) Retirer la chasse : 1 000 lignes restent. (b) Tronquer en
  UNITÉS au lieu d'OCTETS : le cas `é` rougit. (c) Couper au milieu d'une paire de substitution :
  écrire un cas avec `'😀'` répété qui le montre — l'ajouter au Step 1.
- [ ] **Step 6 : vérifications** (noms neufs `LogRing`, `LogLevel`, `take_lines`,
  `dropped_for_tests`, `log_ring` → 0 hors de `src/web/js/`). **Step 7 : commit** —
  `feat(js): console et son anneau borne`.

---
### Task 16 : O6 — chaque opcode, chaque natif, chaque intrinsèque atteints ; le fuzz de la source

**Pourquoi** (§23.4, §24.3, R11, R12) : `-Wswitch -Werror` garantit qu'un opcode a une BRANCHE, pas
qu'il soit ÉMIS ni EXÉCUTÉ ; un natif enregistré que rien n'appelle passe sous
`atteignabilite.py` (le lieur voit la table). O6 ferme le défaut signature du dépôt **par
construction**. Le fuzz de la source (§24.6) n'existe pas (`ls tests/ | grep -i 'js.*fuzz'` →
rien, vérifié) : il entre ici, la bibliothèque complète sous la main.

**Files :** Modify `src/web/js/vm.hpp/.cpp` ; Create `tests/test_web_js_o6.cpp`,
`tests/test_web_js_fuzz.cpp` ; Modify `tests/test_web_js_bench.cpp`.

```cpp
// vm.hpp -- public (les deux autres compteurs existent depuis 11b et 11d) :
  // ⚠️ SUFFIXÉ _for_tests (§23.4) : écrit en production à CHAQUE instruction,
  // lu par O6 seul. Le coût de l'incrémentation est MESURÉ au banc.
  [[nodiscard]] const std::array<uint32_t, kOpCount>& op_counts_for_tests() const { return compte_ops_; }
// privé :
  std::array<uint32_t, kOpCount> compte_ops_{};   // ++compte_ops_[op] dans dispatch(), juste avant executer(op)
```

**Le cas unique** — `web_js_oracle_o6_every_opcode_and_every_native_is_reached_by_the_corpus` :
1. **Le corpus** : les sources JavaScript de TOUS les `tests/test_web_js*.cpp`, SAUF une liste
   FERMÉE de fichiers exclus **par NOM DE FICHIER EXACT**, écrite dans le cas (décision du
   contrôleur, 29 octobre 2026 — jamais une sous-chaîne, qui exclurait en silence un fichier neuf) :
   `test_web_js_o6.cpp`, `test_web_js_fuzz.cpp`, `test_web_js_regex_fuzz.cpp` (le fuzz du satellite,
   tâche R6a). Un fichier ajouté à la liste l'est par une décision écrite ;
   relues à l'exécution (le dossier par `TERMOS_VECTORS_DIR/..` puis `__FILE__`, patron de
   `test_web_html5lib.cpp:20-35`) : un **script** = une suite maximale de littéraux `u"…"` adjacents
   (séparés seulement de blancs), décodés (`\\`, `\"`, `\'`, `\n`, `\t`, `\r`, `\0`, `\xHH`,
   `\uHHHH`, `\UHHHHHHHH`) ; ceux de moins de 3 unités ignorés. ⚠️ Un script construit par
   concaténation C++ (`u"…" + std::u16string(…)`) n'est vu que par morceaux : ces morceaux lèvent
   une `SyntaxError` et ne comptent rien — **imprimer** leur nombre, ne pas le cacher.
2. **Une Vm NEUVE par script** (décision contestée n° 9), `set_max_steps_for_tests(1'000'000)` ;
   les trois tableaux de compteurs **SOMMÉS** dans le cas (les compteurs comptent aussi l'exécution
   de l'amorce : c'est de la production réelle).
3. **Vérifier** qu'aucune case ne vaut zéro, en **NOMMANT** chaque zéro : `kOpInfo[i].nom`,
   `kNatives[i]` (« Array.prototype.find » par `kNomsDePorteurs` + `nom`, ou `%nom`), et
   l'`IntrinsicId`. ⚠️ `Op::kCount` n'est pas un opcode ; `NativeId::FunctionPrototype` est atteint
   par `Function.prototype()` — l'écrire dans un cas s'il manque.
4. Imprimer : le nombre de fichiers lus (**garde de non-vacuité : ≥ 10**), de scripts, de scripts
   en `SyntaxError`, de scripts avortés au budget.

  Si des cases valent zéro au premier passage (attendu : quelques natifs rares — `escape`,
  `Date.prototype.setUTCMilliseconds`…), **ajouter les cas** dans le fichier de leur tâche (pas
  dans `test_web_js_o6.cpp`) : O6 mesure la couverture des tests, il ne la fabrique pas.

**Le fuzz** (`tests/test_web_js_fuzz.cpp`, patron de `test_web_html_fuzz.cpp` SANS
`html_oracles.hpp` — il inclut `web/dom` : interdit à un test js) : un générateur conscient de la
structure (fragments : mots-clés, opérateurs, `{`, `(`, `[`, littéraux, `%`, `/`, `` ` ``,
appels d'intégrées `JSON.parse(`, `.call(`, `new Function(`, `Object.defineProperty(` …), un
xorshift local à graine écrite en dur, `TERMOS_FUZZ_ITERS` (défaut 2 000). **Un seul critère** : ne
pas planter (ASan Debug compris), ne pas boucler (`set_max_steps_for_tests(200'000)` et une
`Interrupt` dont la source s'arrête après N consultations), ne pas dépasser une borne sans la nommer
(toute issue est `Normal`, `Throw`, `Interrupted` ou `Abort` ; un `Abort` porte une cause ≠ `None`).
Un échec imprime **sa graine**.

**Le banc** (`test_web_js_bench.cpp`, il imprime, il n'échoue pas — §24.7) : une boucle de 10⁷
instructions simples, avec et sans `++compte_ops_[op]` (une macro de compilation de test n'existe pas :
mesurer le binaire AVANT cette tâche puis APRÈS, dix passes chacun, min et max, `/proc/loadavg`).
Rapporter l'écart ; la spec (§23.4) dit « à mesurer », pas « à borner ».

- [ ] **Step 1 : les deux cas et le banc.** **Step 2 : rouge** (O6 nomme ses zéros : c'est le
  rouge attendu). **Step 3 : implémenter `compte_ops_`, compléter les cas manquants dans leurs fichiers.**
- [ ] **Step 4 : Release ET Debug ; le fuzz à `TERMOS_FUZZ_ITERS=50000` une fois en Debug** (le
  rapporter : durée, issues par genre).
- [ ] **Step 5 : discrimination.** (a) Ajouter un opcode `Op::Bidon` en fin (avec sa ligne et une
  branche qui ne fait rien) : O6 doit le NOMMER. (b) Ajouter une ligne native jamais installée
  (porteur `Aucun`) : O6 la nomme. (c) Le fuzz : injecter un `abort()` dans un natif rare atteint
  par un fragment et montrer que la graine imprimée le rejoue. Retirer les trois.
- [ ] **Step 6 : vérifications** (`op_counts_for_tests`, `compte_ops_` → 0 hors de `src/web/js/`).
  ⚠️ Le membre s'appelle `compte_ops_` et NON `ops_` : `ops_` existe déjà hors de `web/js`
  (`src/web/engine/interrupt.hpp:80`, `interrupt.cpp:13,14,26`) — la vérification de nom serait
  impossible à tenir.
- [ ] **Step 7 : commit** — `test(js): O6 nomme chaque opcode, natif et intrinseque non atteint ; fuzz de la source`.

---

### Task 17a : test262 — le harnais, le sous-ensemble vendu, les attentes

**Pourquoi** (§24.5, R10) : la vérification la plus lourde du jalon, et **avant** le pont : les
défauts trouvés ici sont des défauts de langage.

**Files :** Create `tests/vectors/test262/` (le sous-ensemble, `harness/`, `PROVENANCE.txt`,
`ATTENTES.txt`, `REGLE.txt`), `tests/test_web_js_test262.cpp` ; Modify `tools/vecteurs.py`
(`--test262 <depot-amont> <dest>` : la sélection PAR LA RÈGLE, jamais à la main).

**La règle écrite** (`REGLE.txt`, appliquée par `vecteurs.py --test262`, relue au rapport) :
- **Zones** (§24.5 — les zones où une erreur est silencieuse) : l'insertion automatique de
  point-virgule (`test/language/asi/`), `ToString` des nombres
  (`test/built-ins/Number/prototype/toString/`, `test/language/types/number/`), la portée de
  `with`/`eval` (`test/language/statements/with/`, `test/language/eval-code/`), les attributs de
  propriété (`test/built-ins/Object/defineProperty/`, `…/getOwnPropertyDescriptor/`), l'objet
  `arguments` lié (`test/language/arguments-object/`), la remontée
  (`test/language/global-code/`, `test/language/function-code/`). **PAS** §15.10 / `RegExp` : c'est
  la tâche R6 du satellite.
- **Exclus par leurs MÉTADONNÉES** (le bloc `/*--- … ---*/` en tête de fichier) : tout fichier dont
  `features:` est non vide (une fonctionnalité postérieure à ES5.1 — `Symbol`, `class`, `Proxy`…),
  dont `flags:` contient `module`, `async`, `onlyStrict` ou `CanBlockIsTrue`, ou dont `includes:`
  nomme un fichier de harnais autre que `assert.js`, `sta.js`, `propertyHelper.js`, `compareArray.js`.
  ⚠️ `onlyStrict` est exclu parce que la sémantique stricte n'est PAS appliquée (§5.3, écart n° 1) ;
  `noStrict` est gardé ; un fichier sans flag tourne UNE fois (non strict).
- **Plafond** : quelques centaines de fichiers au total (§24.5 : « pas des milliers ») ; au-delà,
  les N premiers par ordre de chemin dans chaque zone, N écrit dans la règle. La taille totale de
  `tests/vectors/` est rapportée avant/après (108 Ko aujourd'hui, `du -sh tests/vectors`).

`PROVENANCE.txt` : l'URL amont (`https://github.com/tc39/test262`), **le commit**, la date, le
**SHA-256 de l'archive** téléchargée (dans `/var/tmp/test262/`), la licence (BSD : le fichier
`LICENSE` amont recopié à côté), et le compte par zone.

**Le harnais** : chaque fichier est précédé des fichiers de `includes:` (et toujours `assert.js` +
`sta.js`, comme le veut `INTERPRETING.md` amont) ; un test `negative:` (`phase: parse` ou
`runtime`, `type: SyntaxError`…) réussit s'il LÈVE ce type (lu par `describe_exception`) ; sinon
il réussit s'il termine `Normal`. **D'abord `assert.js` SEUL** (§24.5 : un échec du harnais se
présente comme mille échecs) : un premier cas `web_js_test262_the_assert_harness_runs_alone`
évalue `assert.js` puis `assert(true); assert.sameValue(1, 1); assert.throws(TypeError, function(){
null.x })` — et le RAPPORT le dit. Puis `sta.js`, `propertyHelper.js` (il peut exiger des
intégrées postérieures à ES5.1 : MESURER, et s'il le faut l'exclure par la règle en le disant).

**Les cas** :
- `web_js_test262_the_vendored_subset_runs` — **ne dépend d'AUCUNE variable** : lit
  `tests/vectors/test262/` (par `TERMOS_VECTORS_DIR` puis `__FILE__`), exécute tout ; **assère** le
  nombre de fichiers exécutés = le compte de `PROVENANCE.txt` (garde de non-vacuité), chaque échec
  absent d'`ATTENTES.txt` → échec du cas, chaque ligne d'`ATTENTES.txt` qui PASSE désormais → échec
  aussi (une attente périmée ment) ; imprime passés / échoués attendus / sautés.
- `web_js_test262_the_full_suite_when_asked` — si `TERMOS_TEST262_DIR` est posé, la suite ENTIÈRE
  par la même règle de métadonnées ; sinon il **imprime** « suite entière : 0 fichier,
  TERMOS_TEST262_DIR absent » — jamais un saut silencieux (§24.5).

`ATTENTES.txt` : une ligne par échec connu — `chemin  # raison` — chaque raison relevant d'une de
TROIS sortes (décision du contrôleur, 29 octobre 2026 ; la même forme dans le plan du satellite) :
(1) un écart déclaré (§20.1) ; (2) un défaut à corriger NOMMÉ ; (3) **« ES5.1 §N dit X ; le fichier
vérifie l'édition Y »** — X cité mot pour mot depuis le texte d'ES5.1, une ligne par fichier, jamais
en bloc (test262 vérifie la sémantique COURANTE : ordre des clés, attributs, `arguments`… peuvent y
différer d'ES5.1 sans que le moteur ait tort). ⚠️ Un échec de cette tâche est d'abord **un défaut
du moteur** : le corriger dans la tâche qui possède le code (avec son cas propre dans le fichier de
la tâche), et ne le mettre aux attentes que s'il relève d'une des trois sortes — le dire, un par
un, au rapport.

- [ ] **Step 1 : la règle, l'outil, la vente** (`python3 tools/vecteurs.py --test262 /var/tmp/test262/test262-<commit> tests/vectors/test262`).
- [ ] **Step 2 : `assert.js` seul, vert.** **Step 3 : le sous-ensemble, les attentes.**
- [ ] **Step 4 : Release ET Debug** ; et la suite entière une fois (`TERMOS_TEST262_DIR`), chiffres
  rapportés (pas gravés).
- [ ] **Step 5 : discrimination.** (a) Vider le dossier vendu : le premier cas DOIT rougir (garde de
  non-vacuité). (b) Ajouter à `ATTENTES.txt` un fichier qui passe : rougit. (c) Inverser le jugement
  d'un `negative:` : des centaines d'échecs — le dire.
- [ ] **Step 6 : vérifications** (`du -sh tests/vectors` rapporté ; `couches.py --strict`).
- [ ] **Step 7 : commit** — `test(js): test262, le sous-ensemble vendu par une regle ecrite, et ses attentes`.

---

### Task 17b : la fin de la phase B

**Pourquoi** (R13) : une phase se clôt sur des COMMANDES, pas des affirmations (§25.3), et sur un
état écrit pour la phase C.

- [ ] **Step 1 : la suite entière**, Release puis Debug (ASan/UBSan) : le nombre de cas
  avant (2 028 / 2 027) et après, 0 échec, 0 rapport. `/proc/loadavg` consigné.
- [ ] **Step 2 : la campagne `web_js_*` en mode torture** : chaque cas `*_survive_the_gc_torture`
  et `*_under_gc_torture`, sous ASan, listés avec leur nombre de collectes.
- [ ] **Step 3 : les commandes du §25.3 qui s'appliquent à la phase B**, sorties recopiées :
  - n° 1 : `python3 tools/couches.py --essai` et `--strict` → rc=0 ;
  - n° 2 : `python3 tools/hermeticite.py --essai` et sans argument → rc=0 (rc=2 = PAS DE MESURE) ;
  - n° 3 : RÉCURSIF (les objets de `src/web/js/regex/` compris), avec sa garde de non-vacuité :
    `O=$(find build-release/CMakeFiles/sshos_core.dir/src/web/js -name '*.o'); echo "$O" | grep -c .`
    → > 0 (sinon RIEN N'EST MESURÉ : échec), puis `nm $O | grep _GLOBAL__sub_I_` → VIDE — les
    objets NEUFS compris (`native.cpp.o`, `natives_*.cpp.o`, `casse.cpp.o`, `builtins_boot.cpp.o`,
    `clock.cpp.o`, `random.cpp.o`, `log_ring.cpp.o`, `number.cpp.o`, `regexp.cpp.o`,
    `natives_regexp.cpp.o`, `regex/regex*.cpp.o`) ;
  - n° 5 : `grep -rn "\.collect_garbage()" src/web/` → 1 ligne ; `grep -rn "collect_when_idle();"
    src/web/ | grep -v 'heap\.' | grep -v '//'` → 1 ligne (vm.cpp ; window_heap.cpp n'existe pas
    encore) ; `grep -rn "push_frame" src/` → vm.cpp seul ;
  - n° 7, avec les noms NEUFS de la phase : la boucle sur `native_index bound_target new_native
    new_bound new_box despecialiser own_keys_in_order compile_function compile_bootstrap
    callee_name_at nombre_en_texte texte_en_nombre vers_majuscules canonicaliser LogRing ScriptClock
    RandomSource VmCoutures note_write write_epoch` → 0 partout.
- [ ] **Step 4 : les orphelines** : `python3 -u tools/atteignabilite.py --travail /var/tmp/att`,
  comparé **par ensembles** à la sortie de `navigateur-j3-phase-a` (§25.3 n° 8). Fermées par cette
  phase (doivent disparaître) : `parse_function_parts`, `prevent_extensions`, `set_prototype`
  (supprimée), et `canonicaliser` (déclarée en 10b, fermée par R3 du satellite). Neuves déclarées
  (doivent apparaître, chacune avec sa mention) : `Vm(Heap&, Chunk*)`, `LogRing::take_lines`,
  `Vm::log_ring`. Toute autre ligne nouvelle : un défaut, à corriger.
- [ ] **Step 5 : les retouches de spec**, dans le même commit : §9.2 et §15.2 (exceptions nommées :
  `despecialiser`, et chaque natif `rejouable = false` s'il en existe) ; §12.6 (`ScriptClock`, et les
  deux formats que `Date.parse` relit) ; §12.5 (la citation sur les substituts isolés de `JSON.stringify`,
  éprouvée à la tâche 13) ; §16.1 (`kMaxDepliage`, `kMaxArgumentsApply` — deux constantes non mesurées
  de plus : le compte passe de quatorze à seize, à refaire constante par constante) ; §23.4 (une Vm
  PAR SCRIPT dans O6, décision contestée n° 9) ; §20.2 (`bind` sans `caller`/`arguments` empoisonnés).
  **Et celles du satellite RegExp** (son plan, R6b étape 7, les liste et les vérifie) : §4.6 contre
  §25.1 (l'emplacement : le sous-répertoire `src/web/js/regex/`, plus `bornes.hpp`,
  `regexp.hpp/.cpp`, `natives_regexp.cpp`) ; §11.2 (grammaire d'ES5.1 ÉTENDUE par l'annexe B,
  DecimalEscape entier) ; §11.3 (le jeu d'instructions retenu, la course) ; §11.4 (la valeur relevée
  de `kMaxBacktrackSteps`) ; §12.1 (`RegExp.prototype.exec`/`test` et le constructeur sont des
  HABILLAGES JavaScript autour de `%RegexExecRaw`/`%RegexCreate` — `ToInteger(lastIndex)` peut
  exécuter du JS ; seul `toString` reste un natif) ; §16.1 (`kMaxBacktrackDepth`, une constante non
  mesurée de plus — le compte passe à dix-sept) ; §20 (**l'annexe B d'ES2015 B.1.4 pour les motifs,
  EXTENSION DÉLIBÉRÉE**, licite par ES5.1 §16 : ni un écart, ni un oubli) et §20.1 n° 2
  (`kMaxBacktrackDepth`, `kMaxPatternBytes`) ; §24.5 (la troisième raison admise dans
  `ATTENTES.txt`).
- [ ] **Step 6 : la section « Fin de la phase B — ce qui est vrai, ce qui ne l'est pas encore »**,
  ajoutée à `docs/superpowers/notes/2026-09-03-j3-reprise.md` §1, pour la phase C : la suite
  (chiffres mesurés), ce que `Vm` fait (formes à motif comprises : le satellite est livré), ce qui
  reste en refus nommé (les noms postérieurs à ES5.1, §12.2),
  les orphelines déclarées et leur appelant attendu (`Vm(Heap&, Chunk*)` → `WindowHeap` ;
  `LogRing::take_lines` et `Vm::log_ring` → `PageBindings` ; `VmCoutures` → `PageBindings`), le coût mesuré de
  l'amorce et la décision de l'étape 8 de 12a, et les reports vers C (ceux de la phase A, repris
  tels quels du registre, plus les neufs). Et le registre SDD de la phase B.
- [ ] **Step 7 : commit** — `docs(reprise): la phase B du J3 est livree, et ce qu'elle laisse a la phase C`.

---

## Ce que ce plan ne contient pas

- **Le satellite RegExp** (`web/js/regex`, son propre plan) : littéraux `/…/` (refus de compilation
  conservé, compiler.cpp:450), `RegExp`, `exec`/`test`, `lastIndex` (§12.9, sa ligne), et les
  formes à motif de `match`, `search`, `replace`, `split`. Il consomme `case_table.hpp` et
  `canonicaliser()` (10b), et `%`-intrinsèques qu'il ajoutera à l'amorce.
- **Le pont** (phase C) : `foreign.hpp`, `DomBridge`, `PageBindings` (qui fournira `VmCoutures` et
  réexportera `LogRing::kMaxLogLines`/`kMaxLogLineBytes`), `WindowHeap` (premier appelant de
  `Vm(Heap&, Chunk*)` et de `compile_bootstrap`), `ScriptReport`.
- **Les défauts du J2** (phase D).
