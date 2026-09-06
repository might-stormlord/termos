# Revue adversariale de la spec du jalon 3 — 6 septembre 2026

> **Comment cette revue a été produite.** 13 agents : six relecteurs sur des axes disjoints
> (faits sur le code existant ×2, couches et compilabilité, ES5.1 et le dessin neuf, cohérence
> interne, réentrance/GC/critère), puis **un réfuteur par axe** chargé de CASSER les constats,
> puis une synthèse. 82 constats bruts, 67 distincts après fusion des doublons inter-axes.
>
> ⚠️ **Le chiffre « 1 réfuté sur 82 » est un ARTEFACT de l'orchestration, pas un résultat.**
> Le script appariait verdicts et constats **par titre exact** ; un réfuteur qui reformulait le
> titre voyait son verdict perdu, et le constat passait « non jugé ». **19 des 67 constats n'ont
> donc jamais été réfutés** et n'ont que l'autorité de leur relecteur — ils sont marqués ⚠️ dans
> le corps. Ne pas lire ce rapport comme si tout avait été contre-vérifié.
>
> **Cinq constats ont été rejoués à la main après coup**, et les cinq tiennent : C1 (`essai()`
> n'appelle jamais `scan()` — `grep -n 'scan(' tools/couches.py` rend deux lignes, 182 et 378),
> C2 (`point_d_insertion()` plafonne à `kMaxProfondeur`, tree_builder.cpp:71-74), C3 (le
> `static_assert` passe avec trois opcodes et deux lignes de table, compilé sous les drapeaux du
> projet), M2 (`web/dom/document.hpp:13` inclut `web/url/url.hpp`, donc le `-MM` du §4.7 sort
> `src/web/url/url.hpp` et la commande annoncée « VIDE » serait rouge), M27 (la remarque sur les
> copies vit à `tests/test_golden.cpp:95` et porte sur un autre garde ; le maître nomme `TzGuard`
> une fois et ne dit rien de copies).
>
> **Ce que la revue n'a PAS couvert** est au §E, et ce n'est pas un détail : rien du dépôt n'a été
> compilé ni exécuté, ECMA-262 n'a jamais été ouvert (les numéros de paragraphe ES5.1 viennent de
> la mémoire des relecteurs, le comportement a été éprouvé contre Node 20, qui implémente
> l'Annexe B), et `atteignabilite.py` n'a jamais tourné.

---

# Revue de `docs/superpowers/specs/2026-09-05-jalon-3-javascript-design.md`
## Synthèse des six axes, après réfutation

**Périmètre du document relu** : 2 724 lignes (le brief en annonçait 2 725 — deux axes ont mesuré 2 724 indépendamment ; le document n'annonce lui-même aucun nombre de lignes, ce n'est donc pas un défaut, mais les renvois de ce rapport sont calibrés sur 2 724), 28 sections (`grep -c '^## '` = 28, exact).

**Ce qui reste** : 81 constats ont survécu à la réfutation (un seul a été jeté). Après fusion des doublons inter-axes : **67 constats distincts — 6 critiques, 27 majeurs, 34 mineurs.**

**Comment lire les marqueurs** :

| Marqueur | Sens |
|---|---|
| ✅ **confirmé** | un réfuteur a rejoué la preuve du relecteur et l'a tenue, souvent en fermant des maillons que le relecteur n'avait pas montrés |
| ✏️ **reformulé** | le fait tient, mais l'énoncé du relecteur a été corrigé (chiffre faux, citation glissée, conséquence trop forte). **C'est la version corrigée qui est reprise ici**, pas l'originale |
| ⚠️ **non refuté** | aucun réfuteur ne l'a repris. Le constat n'a que l'autorité de son relecteur. Sa preuve est rejouable, mais personne ne l'a rejouée. **19 des 67 sont dans ce cas** (1 critique, 13 majeurs, 5 mineurs) |
| 🔗 **n axes** | plusieurs relecteurs, partis d'angles différents, sont tombés sur le même défaut. C'est un signal de force, pas une redite |

Douze défauts ont été trouvés deux ou trois fois par des axes qui ne se parlaient pas. Ils sont signalés `🔗`.

---

# A. CRITIQUES (6)

---

### C1 — §18.4, l.2184 : le témoin qui doit prouver la fermeture du trou n°1 est vert avant et après le correctif ✅ 🔗 *(faits-2 ; le filet de secours a été testé et il est aveugle au même chemin)*

**Défaut.** Le §18.3 n°1 diagnostique juste le trou (`scan()` jette l'arête `web/js/../dom/host.hpp` avant que le test `".."` de `refus()` la voie, parce que `couche()` la range en `web/js` == `c_de` et que `scan()` ne garde que `c_de != c_vers`, couches.py:213), mais le §18.4 loge le témoin dans la liste des positifs d'`essai()` — or `essai()` fabrique ses tuples à la main et les passe **directement** à `refus()` (couches.py:343), sans jamais traverser `scan()`.

**Conséquence.** `refus()` attrape déjà cette chaîne aujourd'hui : le témoin est vert avant le correctif et vert après, quelle que soit la branche retenue (normaliser `couche()` ou lever le filtre de `scan()`), puisque `couche()` n'est même pas appelée sur un tuple fabriqué. La tâche 1 peut livrer `couches.py` avec le trou intact et une épreuve verte. **Et il n'y a pas de filet** : la commande n°2 du §25.3, « la seule preuve valable », est aveugle au même chemin — `g++ -MM` rend littéralement `src/web/js/../dom/host.hpp`, chaîne qui **contient** `src/web/js/`, donc le `grep -v 'src/web/js/\|…'` l'avale et la sortie est VIDE, c'est-à-dire verte, alors que l'include résout sur `src/web/dom/host.hpp`. Les deux gardes mécaniques du jalon passent au vert sur l'arête exacte que le jalon existe pour interdire. Bout-en-bout rejoué : arbre-témoin de deux fichiers → `=== 0 arete(s) interdite(s) ===`, rc=0.

**Correctif.** Donner à `essai()` une **seconde moitié qui exerce `scan()`** : écrire un arbre-témoin minuscule dans un répertoire temporaire (un `#include "web/js/../dom/host.hpp"` sous `src/web/js/`, un `#include "web/dom/document.hpp"` sous `tests/test_web_js_faux.cpp`), appeler `scan()` dessus, vérifier que les deux arêtes ressortent. Exiger le rouge-puis-vert : lancer cette moitié **avant** le correctif de `couche()` et consigner qu'elle échoue. Le même défaut de placement frappe le trou n°2 (balayage de `tests/`, hors de `scan()` puisque `src = os.path.join(racine, "src")`, couches.py:197) : aucun témoin logé dans `essai()` ne peut le voir, et le §18.4 n'en liste d'ailleurs aucun pour `tests/` alors que le §25.2 tâche 1 en fait une livraison. Le correctif proposé ne heurte aucune contrainte : pas de fil, pas de ctor global, hors de `CMakeLists.txt`, hors du glob non récursif de `tests/`.

**Réserves à conserver.** « Il ne prouve rien » est trop fort : le témoin gèle le test `".."` de `refus()` comme garde de non-régression, ce qui a une valeur — simplement pas celle annoncée. « Les six autres positifs » est faux : il y en a **sept** autres. Et le §25.2 tâche 1 liste explicitement « la normalisation des `..` » comme livrable : le trou n'est pas garanti de survivre, il est garanti de **n'être mesuré par rien** — c'est la leçon « une sonde aveugle au défaut qu'elle couvre ».

---

### C2 — §17.1, l.1945 : le prédicat de liaison tronque `open_` sur tout document plus profond que le plafond ✅ *(faits-2)*

**Défaut.** Le correctif de la moitié 1 (« couper `open_` au premier `i` tel que `parent_of(open_[i].id) != open_[i-1].id` ») suppose que `open_` est une chaîne de parenté — ce que la spec **écrit noir sur blanc** à la l.1941 (« `open_` est un chemin dans l'arbre par construction »). C'est faux au-delà de `kMaxProfondeur` : `point_d_insertion()` (tree_builder.cpp:71-74) rend `open_[kMaxProfondeur - 1].id` dès que la pile dépasse 256, donc tous les éléments d'indice ≥ 257 ont le même parent `open_[255]`.

**Conséquence.** Arithmétique refaite et tenue : le prédicat tient jusqu'à `i=256` inclus et **casse à `i=257`**. Sur tout document ayant 258 éléments simultanément ouverts et un `<script>`, `resume_after_script()` amputerait `open_` de tout ce qui dépasse 257 entrées. Le dégât est celui que le commentaire de `point_d_insertion()` nomme en toutes lettres : « tronquer la pile ferait correspondre un `</b>` excédentaire à un `<b>` **antérieur** et dépilerait à travers lui, ce qui déplacerait du contenu ». Rendu faux qui se lit sans se remarquer — la pire classe du dépôt. Le déclencheur n'est pas théorique : `web_html_tree_a_very_deep_document_stays_under_the_depth_ceiling` (tests/test_web_html.cpp:716) construit déjà 3 000 `<b>` imbriqués ; il suffit d'y glisser un `<script>` inoffensif. L'invariant survit aux dépilements (`close_open` fait `open_.resize()`, jamais un trou), il n'y a donc pas d'échappatoire par l'historique de la pile.

**Correctif.** Écrire le prédicat **contre `point_d_insertion()` et non contre `current()`** : n'appliquer le test de liaison que pour `i < kMaxProfondeur`, et pour `i >= kMaxProfondeur` tester `parent_of(open_[i].id) == open_[kMaxProfondeur - 1].id`. Ajouter le cas discriminant : un document de 300 niveaux imbriqués contenant un `<script>` inoffensif, dont les balises fermantes se rapparient **exactement** comme sans script (frère de `web_html_tree_a_very_deep_document_stays_under_the_depth_ceiling`). Corriger aussi la l.1941, qui affirme la prémisse fausse.

**Réserve.** Le relecteur écrivait « la spec ne dit nulle part que la pile serait une chaîne — elle le suppose sans le dire » ; c'est faux et dans le sens qui l'affaiblit à tort : elle le **dit**, l.1941. Le déclencheur exige une page à la fois très profonde et scriptée.

---

### C3 — §6.3, l.591 : le `static_assert` de la table d'opcodes est tautologique ✅ *(couches)*

**Défaut.** `kOpInfo` est déclarée `std::array<OpInfo, static_cast<size_t>(Op::kCount)>` : `kOpInfo.size()` **vaut** `Op::kCount` par définition du type ; l'assertion ne peut jamais échouer. L'initialisation agrégée courte est légale, les entrées restantes sont value-initialisées.

**Conséquence.** Le commentaire de la l.592 (« un opcode neuf sans sa ligne de table **ne compile pas** ») affirme l'inverse de ce que fait le compilateur, **sous les drapeaux exacts du projet** (CMakeLists.txt:8 : `-Wall -Wextra -Wpedantic -Werror`, `-O2` en Release, g++ 15.2.0 ; rejoué, rc=0). L'opcode surnuméraire obtient `nom == ""` et surtout `operandes == 0` : le décodeur avance d'un cran de **trop peu** et lit l'octet d'opérande comme l'opcode suivant. Flux mal lu, sans plantage — la classe de défaut nommée en tête de la spec, produite par le garde même qui devait la fermer.

**Correctif.** Déduire la **taille de l'initialisateur**, jamais de `kCount` : `inline constexpr OpInfo kOpInfo[] = { … };` puis `static_assert(std::size(kOpInfo) == static_cast<size_t>(Op::kCount), "…");`. Vérifié : cette forme échoue bien, avec `note: the comparison reduces to '(2 == 3)'`.

**Réserves.** La rédaction du relecteur avait la **direction inversée** (« fera avancer `pc_` d'un cran de trop ») : ne pas la recopier telle quelle. La remarque sur la table du §12.2 (l.1224) est conditionnelle et invérifiable : le §12.2 (l.1222-1226) ne montre aucun code.

---

### C4 — §5.4, l.438-439 : une seule sorte de maillon de portée ne peut pas rendre à la fois `with` et une portée déclarative ✅ *(es51)*

**Défaut.** « Un environnement est un `Obj`, et la résolution d'un nom remonte une chaîne d'`Obj` ». ES5.1 a **deux** sortes d'enregistrements d'environnement, et les différences sont observables ; le document n'écrit nulle part la nature d'un maillon, ni `ImplicitThisValue`, ni le prototype d'une portée (`grep '`with`'` → l.397, 443, 2543 seulement).

**Conséquence.** Trois divergences silencieuses, toutes rejouées : (a) **recherche** — sous `with`, `[[HasProperty]]` suit la chaîne de prototypes (`var proto={h:9}; with(Object.create(proto)){r=h}` → 9) ; en portée déclarative non. Si un `Obj` de portée hérite d'`Object.prototype`, `toString`/`valueOf`/`hasOwnProperty`/`constructor` se résolvent au premier maillon et masquent la variable externe du même nom ; (b) **`delete`** — sur une liaison déclarative il rend `false` et la liaison survit (`[false,'number']`), sur une propriété de l'objet d'un `with` il rend `true` et supprime (`[true,false]`) ; (c) **`this` implicite** — `with(o){ f() }` doit appeler `f` avec `this === o` (rejoué : rend `"o"`), c'est-à-dire exactement l'idiome `with(document){ write("…") }`, dans le domaine du jalon.

**Renfort du réfuteur, qui rend le maillon unique impossible dans les trois sens.** La résolution d'un identifiant **au global** doit, elle, traverser la chaîne de prototypes (`typeof hasOwnProperty === "function"` sans déclaration) : « propriété propre partout » est faux au maillon global comme sous `with`, et « prototypes partout » est faux en portée déclarative.

**Correctif.** Écrire au §5.4 que le maillon porte un **drapeau de nature** (déclaratif / objet de `with` / global), et les règles qui en dépendent : recherche par propriété propre seule pour un maillon déclaratif (et prototype nul sur son `Obj`) contre `[[HasProperty]]` prototype-conscient pour `with` et pour le global ; `DeclVar`/`DeclFun`/les paramètres posent `configurable = false` ; l'appel d'un nom résolu dans un maillon `with` passe l'objet en `this`. Quatre cas : `var x; delete x === false` ; `var toString` non masqué depuis une fonction imbriquée ; `with(o){ f() }` avec `this === o` ; propriété héritée visible sous `with`.

**Réserves.** `PushWith` existe déjà comme opcode distinct (l.700) : la distinction est faite au **site d'empilement**, il reste à la porter au **site de recherche**. Le §24.5 vend un sous-ensemble test262 sur « la portée de `with`/`eval` », donc les tests mordraient. Une citation glisse : « delete sur une variable rend false » est l.429, pas l.431 (l.431 est vide).

---

### C5 — §17.1, l.1978-1987 : le correctif des poignées en cache emploie le prédicat que le §17.1 vient de rejeter, et `html_` détaché vide la page en silence ✅ (majeur) / ⚠️ (critique) 🔗 *(faits-1 confirmé à majeur ; cohérence non refuté à critique — deux axes, deux angles)*

**Défaut.** La moitié 1 tranche : « le prédicat n'est pas la **vie**, c'est la **liaison** », parce que `alive()` ne couvre qu'une des trois formes. Trois paragraphes plus bas, le correctif des poignées en cache est écrit avec exactement le prédicat rejeté (`if (!mut_.alive(head_)) …`), et la phrase « `html_` est sauf : la racine refuse `textContent` et `destroy()` refuse la racine » ne couvre que la **destruction**, jamais le **détachement**.

**Conséquence.** Chaîne fermée maillon par maillon par les deux réfuteurs : `document.removeChild(<html>)` est dans la surface livrée au J2 (host.cpp:247-256 ; `removeChild` est annoncé par `method_names()` pour un `Document`, host.cpp:94 ; `firstChild`/`nextSibling` sont dans `property_names()`, host.cpp:88 — aucun verbe neuf du §13.7 n'est requis) ; `Mutation::remove()` **détache sans toucher `gen`** (mutation.cpp:272-282) ; `detach()` n'a aucun garde sur un enfant de la racine ; le créneau 0 est bien `NodeKind::Document`, `root_ = NodeId{0,1}` (document.cpp:14-18), donc les deux préconditions de `removeChild` passent. `html_` reste `alive()` **et** `.valid()`, `ensure_html()` teste `html_.valid()` (tree_builder.cpp:80) et le **rempile**, `ensure_body()` rempile `body_` détaché sur `open_` et le rend comme parent, `insert_before()` ne contrôle jamais l'attachement du parent, `Document::body()` descend depuis `root_` (document.cpp:95-96) et rend `kNullNode` (`child_named(kNullNode, …)` ne plante pas, document.cpp:85-86), `block_owners()` sort (reading_mode.cpp:393). **Page vide — sans exception, sans rangée, sans journal.** Et les deux correctifs retenus le manquent : le prédicat de liaison tronque `open_` à vide, puis `ensure_html()`/`ensure_body()` rempilent la même poignée détachée.

**Correctif.** Ajouter `html_` comme **cinquième poignée en cache** et poser aux quatre le **même prédicat qu'à `open_` : la liaison, pas la vie.** Dans `revalidate_open_elements()` (voir m6 pour la place), remettre à `kNullNode` toute poignée dont la chaîne de parents n'atteint plus `root_` — ce qui exige le `Mutation::parent_of(NodeId)` que le §17.1 budgète déjà pour la moitié 1, et rend le correctif des deux moitiés homogène. Remplacer « `html_` est sauf » par la raison exacte : `<html>` ne peut pas être **détruit** (`set_property("textContent")` rend `NotWritable` sur un `Document`, host.cpp:158) mais il peut être **détaché**. Cas discriminant qui n'asserte ni `alive()` ni `open_.size()` : après `document.removeChild(document.firstChild); document.write('<p>x')`, le `<p>` écrit est atteignable depuis `doc.body()`.

**Réserves.** « Deux caractères de script suffisent » ne veut rien dire — à supprimer. `document.firstChild.nextSibling` suppose un DOCTYPE ; sans DOCTYPE c'est `document.firstChild` tout court. Le défaut ne dépend d'aucun des deux. L'axe faits-1 (qui a rejoué la chaîne) le classe **majeur** ; l'axe cohérence, non refuté, le classe **critique**.

---

### C6 — §9.4/§9.5/§13.1, l.822-834 et l.1352-1370 : la coercition des arguments d'une méthode du pont n'a aucun porteur déclaré ⚠️ 🔗 *(cohérence + risques, deux axes, aucun refuté)*

**Défaut.** La l.822 fait de la coercition des arguments d'un `CallMethod` vers le pont un opcode (`Step::Pushed`), et la l.843 (répétée l.1211) dit que la spécification de coercition par argument est portée par `NativeEntry`. Mais une méthode du pont **n'est pas un `NativeEntry`** : le §14.1[6] la matérialise en `Fun{méthode étrangère, payload, "write"}` produite par `DomBridge::get`, et `js::Foreign` (l.1352-1370) n'expose que `get`/`set`/`call`/`enumerate`/`last_error`/`class_name` — aucune ne rend une spécification d'arguments.

**Conséquence.** La coercition ne peut pas être uniforme, et les deux issues sont fausses : un `ToString` uniforme transformerait l'enveloppe de nœud de `appendChild(n)` en chaîne (host.cpp:237 exige `std::holds_alternative<NodeId>` → `WrongType`) ; aucune coercition rend `document.write(42)` et `setAttribute('width',100)` — deux motifs très courants — des `TypeError` (host.cpp:267 exige `as_string(args[0]) != nullptr`), et rend **impossible le cas d'ouverture obligatoire du jalon** de la l.834, `document.write({toString: function(){ document.write('<i>a'); return '<b>b'; }})`, puisque `to_host_value` rend `WrongType` sur tout `Obj` qui n'est pas une enveloppe de nœud (l.1467, « POINT. »). La troisième issue — coercer dans `to_host_value()` — est interdite en toutes lettres par le §13.4 (l.1466-1468) et nommée par le §9.4 (l.830-834) « exactement la porte que la décision 2 existe pour condamner ».

**Correctif.** Ajouter au §13.1 une virtuelle qui rend la spécification, p. ex. `[[nodiscard]] virtual ArgSpec arg_spec(ForeignRef, Str* nom, size_t i) const = 0;` rendant `{None, ToString, ToNumber, ToObject}`, consultée par le **répartiteur** avant de pousser la trame de coercition, avec le même vocabulaire que `NativeEntry`. `DomBridge` la remplit depuis une table `inline constexpr` par nom, jumelle des deux tables de `DomHost` : `write` → `ToString` ; `appendChild`/`removeChild`/`insertBefore` → `None` ; `getAttribute`/`setAttribute` → `ToString`. Écrire la table au §13.7 à côté des six verbes ; ajouter à O7 deux témoins (`document.write(42)` → `"42"` ; `appendChild(nœud)` → pas de coercition) ; et écrire au §21 que cette virtuelle fait partie de la surface que le J4 réécrit. **Alternative acceptable et à trancher explicitement** : déclarer la coercition des méthodes du pont hors périmètre au J3 et **retirer le cas d'ouverture du §9.4**.

**Réserve.** Aucun réfuteur n'a repris ce constat. Il est porté par deux axes indépendants qui l'ont écrit sous deux angles (l'interface `Foreign` d'un côté, le cas d'ouverture de l'autre) et il cite du code J2 vérifiable aujourd'hui (host.cpp:237 et :267) — mais personne n'a rejoué ces deux lignes.

---

# B. MAJEURS (27)

## B.1 — Les gardes mécaniques qui mentiraient

### M1 — §4.7, l.368-374 (repris l.2618-2621) : la « seule preuve valable » rend VIDE, c'est-à-dire VERT, quand elle n'a rien mesuré ✏️ *(couches, gravité abaissée de critique à majeur)*

**Défaut.** Le pipeline `g++ -MM … | tr ' ' '\n' | grep 'src/web/' | grep -v …` n'a aucune garde de rc ni de non-vacuité : si `g++ -MM` échoue (un en-tête encore absent en cours de tâche, un `-I` mal orthographié) ou si le glob ne correspond à rien, l'erreur part sur stderr et le pipeline rend VIDE — le verdict de succès que la spec écrit quatre fois (l.370, 374, 2619, 2621).

**Conséquence.** Rejoué trois fois : glob vide → stdout vide ; en-tête manquant avec le vrai `-I src` du dépôt → stdout **vide**, l'arête `web/dom` disparaît avec le reste. C'est le mode « vert sans avoir rien mesuré » contre lequel `tools/couches.py:387` et `tools/balayage.py:189` portent chacun une garde rc=2 depuis la revue finale du J1. **Portée réelle, corrigée par le réfuteur** : un include **direct** de `web/dom` depuis `web/js` reste attrapé par la commande n°1 (`couches.py --strict`, la paire est déjà dans `INTERDIT`) — c'est ce qui fait tomber la gravité. Ce que le vert silencieux perd, c'est la fermeture **transitive**, précisément ce que la commande n°2 existe pour voir et que `couches.py` déclare hors de sa portée (docstring l.15-21).

**Correctif.** `dep=$(g++ … -MM …) || exit 2` (ou `set -o pipefail` + contrôle du rc séparé), plus une garde de non-vacuité (`ls src/web/js/*.cpp | wc -l` non nul, et nombre de lignes de dépendance non nul, sortie 2 sinon). Inscrire les deux gardes **dans le §25.3 à côté de la commande**, pas seulement dans la prose.

---

### M2 — §4.7, l.374 et l.2621 : le filtre pour `web/bind` oublie `src/web/url/` — la commande sera ROUGE dès la première compilation, sur une dépendance obligatoire ✅ 🔗 *(couches confirmé + risques non refuté)*

**Défaut.** Le §13.6 l.1530 impose `dom::DomHost host_` **en membre par valeur** et `dom::Document&` en paramètre : `web/bind` doit inclure `web/dom/host.hpp`. Or host.hpp:35 inclut `web/dom/document.hpp`, qui inclut `web/url/url.hpp` (document.hpp:13, pour `Document::base_url()`). `src/web/url/url.hpp` est absent de la liste `grep -v`.

**Conséquence.** Rejoué à l'identique : la commande rend **une ligne** là où la spec écrit `# -> VIDE`. Au premier lancement de la liste de vérification, la seule preuve d'herméticité du jalon est rouge **sur du code juste**. Le réflexe est d'élargir le `grep -v` jusqu'à ce qu'elle passe, et l'exclusion ainsi relâchée ne prouve plus rien — exactement la dégradation que le §4.7 existe pour éviter.

**Correctif.** Ajouter `src/web/url/` aux deux `grep -v`, **avec sa raison en regard** (« `url.hpp` arrive par `document.hpp`, que `host.hpp` inclut ; `web/url` est une feuille de type-valeur »). Mieux : remplacer l'exclusion par une **inclusion explicite**, forme qui ne se relâche pas — `grep -vE '^src/web/(js|bind|dom|url)/|^src/web/engine/interrupt\.hpp$'`.

**Réserve, à ne pas emporter en bloc.** Le second volet du correctif proposé — ajouter `"web/url"` à `_BIND_AUTORISE` (§18.2, l.**2117**, pas 2115) — **ouvre une arête dont rien n'a besoin** : `web/bind` n'a aucune raison d'inclure `web/url` directement. `couches.py` (direct) et `-MM` (transitif) ne mesurent pas la même chose ; ce n'est pas une contradiction à réparer en élargissant la règle, c'est la division du travail que le §18.3 documente déjà.

---

### M3 — §25.3 commande n°4, l.2628 : elle rendra une ligne — mais sur un **commentaire**. Faux vert ✏️ *(couches ; le sens du défaut a été inversé par le réfuteur)*

**Défaut.** `grep -rn "DomHost [a-z_]*[({]"` est écrit sur une **forme d'initialisation**, pas sur un type : il ne matche ni `dom::DomHost host_;` (§13.6 l.1530) ni la liste d'initialisation `host_(doc)`.

**Conséquence — corrigée, et pire que ce que le relecteur annonçait.** Ce n'est pas un faux rouge : le commentaire que le §14.2 **écrit lui-même** à la l.**1672** (`// Et c'est ICI que \`dom::DomHost host_{doc_}\` naît`) contient « DomHost host_{ », passe le filtre `grep -v "host.hpp\|host.cpp"`, et fait rendre **exactement une ligne**. Le critère de jalon « le constructeur de production de `DomHost` existe » sera déclaré **tenu sur un commentaire**. Faux vert — la panne la plus chère pour ce projet.

**Correctif.** Écrire la commande sur le **type** et **exclure les commentaires**, p. ex. `grep -rnE "^[^/]*(dom::)?DomHost[[:space:]]+[a-z_]+[[:space:]]*[;({]" src/ --include=*.cpp --include=*.hpp | grep -v '^src/web/dom/host\.'`. Et **fixer la forme du membre entre §4.3 l.272, §13.6 l.1530 et §14.2 l.1672 avant de compter les lignes attendues** : `host_{doc_}` est impossible avec les trois seuls membres que le §13.6 déclare (`host_`, `vm_`, `pont_`). Corriger aussi `grep -v "host.hpp\|host.cpp"` en `grep -v '^src/web/dom/host\.'` : le motif actuel filtre par **contenu de ligne** et jetterait tout chemin finissant par « host.cpp ».

**Réserve.** Le correctif que le relecteur proposait est faux sur son propre compte : `grep -rnE "(dom::)?DomHost[[:space:]]+[a-z_]+…"` rend **deux** lignes sur le témoin (le membre **et** le commentaire), pas « 1 ligne ». Aucune forme sans exclusion de commentaire ne tient.

---

### M4 — §13.2, l.1384 et §25.3 n°6, l.2637 : « `dom_bridge.hpp` est le seul fichier du dépôt qui inclue à la fois `web/js` et `web/dom` » est contredit par le §13.6 ✏️ 🔗 *(couches reformulé + risques non refuté)*

**Défaut.** Le §13.6 l.1530-1531 met `dom::DomHost host_` **et** `js::Vm vm_` en membres **par valeur** : `bindings.hpp` doit inclure les deux côtés. Sans échappatoire.

**Conséquence.** La phrase de la l.1384 est fausse, et la commande n°6 (annoncée « → `dom_bridge.*` seul ») ne rendra pas ce qu'elle annonce. Le trou n°3 du §18.3 — « c'est un `grep -l` de trois lignes, ou c'est une phrase » — est le seul garde de cette phrase, et il échouera à la tâche 11.

**Correctif.** Deux voies, à trancher et à écrire une fois. (a) Reformuler : « les seuls fichiers qui voient les deux côtés sont **sous `src/web/bind/`** », et écrire la n°6 en conséquence : `grep -rl 'include "web/js/' src/ | xargs grep -l 'include "web/dom/' | grep -v '^src/web/bind/'   # -> RIEN`. (b) Ou donner à `PageBindings` le pimpl que `JsRuntime` a déjà (§4.3) — auquel cas la l.1384 redevient vraie, mais cela doit être **écrit au §13.6**, pas supposé.

**Réserve importante, mesurée.** Le fichier **forcé** est `bindings.hpp` — **pas** `convert.hpp`. Le réfuteur a compilé la signature exacte de la l.1462 en ne déclarant `web/js` que par anticipation (`enum class ForeignStatus : uint8_t;` — une déclaration opaque rend le type complet — et `class Value;` employé par référence) : rc=0 sous les drapeaux du projet. `dom::HostValue` force bien `host.hpp` (c'est un alias `using`, host.hpp:55), mais rien ne force `convert.hpp` à inclure `web/js`. Le compte forcé est **deux** fichiers, pas trois. Et la n°6 grep `src/` entier, `.cpp` compris : les trois `.cpp` y entreront de toute façon.

---

### M5 — §4.5, l.320 : la contrainte de nommage est violée neuf fois par les extraits de la spec elle-même, et la commande n°7 ne peut voir aucune des neuf ✅ *(couches)*

**Défaut.** Le §4.5 interdit « tout nom déjà porté par un autre module » parce que `balayage.py` indexe par **nom nu** (tools/balayage.py:96 jette la portée `(?:\w+::)*` ; `compte()` l.159 compte `nom\s*(` dans tout `src/`). Or les extraits des §6.1, §7, §13.1 et §13.2 introduisent `kind()` (l.490), `type()` (l.514), `cell()` (l.523), `data()` (l.619), `at()` (l.620), `collect()` (l.911), `valid()` (l.1345), `get()` (l.1357), `set()` (l.1358) — les neuf sont déjà déclarés **et déjà appelés en production** ailleurs : job.hpp:54 (15 appels), document.hpp:61 (32), document.hpp:242 (47), modes.hpp:54 (50), modes.hpp:47 (1), parser.hpp:62 (10), screen.hpp:206 (12), menu.hpp:56 (1), node.hpp:22 (44). Les neuf sites ont été rouverts un à un par le réfuteur.

**Conséquence.** Livrée sans appelant, chacune ressortira `src=N>0` et restera **invisible** à `balayage.py` : c'est le mécanisme exact de `Page::text_in_range` que le §4.5 cite lui-même (vérifié : `DisplayList::text_in_range` display_list.hpp:159 appelée html_page.cpp:203 masque la virtuelle pure page.hpp:109, sous un paragraphe « ORPHELINE DÉCLARÉE »). C'est le défaut signature du projet, quatorze fois. La commande n°7 (l.2640) n'y peut rien : elle cherche `class Parser\b`, `::run(` et `::layout(` **dans** `web/js` et `web/bind` — elle ne voit ni une méthode déclarée en en-tête (pas de `::`), ni `next()` que le §4.5 interdit pourtant, ni aucun des neuf ; et elle est orientée à l'envers (elle cherche les noms interdits dans les modules neufs, jamais les noms neufs dans le reste de `src/`). Rejouée : rc=1, aucune sortie.

**Correctif.** (a) Étendre la liste des noms interdits du §4.5 aux neuf mesurés, **ou** accepter la collision explicitement en écrivant au §23.4 que ces neuf-là sont hors de portée de `balayage.py` et que leur filet est O6/O7 seul — mais ne pas les laisser sous une règle qu'ils violent. (b) Remplacer la commande n°7 par le sens utile : `for n in <les noms publics neufs>; do echo -n "$n "; grep -rn "\b$n\s*(" src/ --include=*.hpp | grep -v 'src/web/\(js\|bind\)/' | wc -l; done   # -> 0 partout`, exécutée **à la tâche qui introduit le nom**, comme la l.322 le demande déjà.

**Réserves.** « Neuf » est le compte des noms **testés**, pas un exhaustif prouvé — le réfuteur a étendu le balayage à 24 noms de plus (`call`, `enumerate`, `compile`, `eval`, `dispatch`, `undefined`, `null`, `boolean`, `number`, `string`, `object`, `function`, `pressure`, `last_error`, `class_name`, `trace_roots`, `write`, `append`, `size`, `clear`, `reset`, `next`, `run`, `layout`) sans trouver de collision supplémentaire, ce qui **appuie** neuf sans le démontrer. Et le §4.5 l.322-323 place déjà la vérification d'unicité « à la tâche qui l'introduit, pas à la revue finale » : la n°7 est partielle en partie par construction.

---

### M6 — §4.1 l.239-240 et §18.2 l.2154 : « `common/` est la seule couche sans aucune règle » est faux (onze couches), et le correctif prescrit est l'énumération fermée que `couches.py` documente comme sa propre faute passée ✅ 🔗 *(trois axes : faits-1, couches, cohérence)*

**Défaut.** Mesuré et rejoué : **onze** couches présentes dans `src/` ne sont nommées par aucune règle de `couches.py`, dans aucun sens — `app, apps, client, common, input, main.cpp, pty, render, shell, vt, wm`. `couches.py:243` met explicitement `render/` et `common/` sur le même plan (« sinon chaque include de render/ ou common/ demanderait une entree »). Et le correctif prescrit l.2158, `INTERDIT |= {("common", "web/" + m) for m in (…)}`, est une **énumération fermée de modules existants** — exactement ce que `couches.py:85` écrit noir sur blanc (« Un ensemble ferme ne peut pas exprimer une regle sur un ensemble OUVERT »), au terme d'un bloc racontant que `web/js`, nommé dans le commentaire même, manquait à l'énumération.

**Conséquence.** Le chemin à deux sauts n'est pas propre à `common/` : `web/js → render/cell.hpp → web/dom/node.hpp` reste **entièrement autorisé** après le correctif énuméré, et `render/` n'est pas une couche que personne ne traverse (`src/web/` inclut déjà `render/` en 7 fichiers : wire.hpp:13-14, display_list.hpp:10-11, html_page.cpp:7, renderer.cpp:21-22 ; et `input/` par web/renderer). `common → web/css` (J4) serait autorisé par oubli.

**Correctif.** (a) Corriger la prose aux **deux** occurrences (l.240 et l.2154) : « onze couches n'ont aucune règle dans les deux sens ; `common/` et `render/` sont les deux qui sont réellement traversées par `web/` aujourd'hui ». (b) Écrire la fermeture en **règle** et non en paires, conformément au §18.2 : un prédicat câblé dans `refus()`, `def _hors_web_interdit(a, b): return (not a.startswith("web/")) and a not in (<liste blanche>) and b.startswith("web/")`, avec son témoin positif (`render → web/dom`) et son témoin négatif (`apps/browser → web/wire`). (c) **La liste blanche doit porter `main.cpp → web/renderer`** en plus de `apps/browser → {web/wire, web/url}` : `src/main.cpp` inclut `web/renderer/renderer.hpp`, et sans cette entrée `couches.py --strict` passe au rouge.

**Réserves, toutes mesurées.** La l.2154 est dans le §18.**2** (qui commence à 2114), **pas** le §18.3 (2160). Les deux occurrences ne sont **pas** « répétées mot pour mot » : deux rédactions différentes. Et surtout — **le second saut n'existe pas aujourd'hui** : `grep -rn '#include "web/' src/render/ src/input/ src/common/` ne rend RIEN. Le chemin est **autorisé**, pas **emprunté** ; ne pas recopier « existe ». Enfin, la preuve du §4.7 (`g++ -MM`) est **transitive** et fermerait réellement ce chemin ; c'est l'item n°2 de la liste de vérification mécanique du §25.3, pas une discipline humaine — c'est ce qui a fait qu'un des trois axes classait ce constat mineur. Les deux autres l'ont gardé majeur à cause du (b)/(c).

---

## B.2 — Le canal de diagnostic

### M7 — §19.3, l.2277 : « la rangée est semée pour **tout** élément `<script>` » — un `<script>` du `<head>` n'en a jamais eu, et le diagnostic du J3 en héritera ✅ *(faits-1)*

**Défaut.** La rangée n'est semée que dans `build_block()`, qui ne voit que les propriétaires rendus par `block_owners()`, qui **part de `doc.body()`** (reading_mode.cpp:392-393). reading_mode.cpp:35-37 l'écrit déjà : « Un `<script>` du `<head>` reste invisible malgré tout ».

**Conséquence.** Le §19.2 branche la rangée de diagnostic du J3 (« ⟨JavaScript : *message*⟩ ») sur **exactement la même branche** `<script>` de `build_block()`. Or un `<script>` du `<head>` **s'exécute bien** au J3 : la branche `if (n == "script" && script_element_.valid())` de tree_builder.cpp:390 rend `Action::RunScript` **sans aucun test d'emplacement**, et `script_element_` est posé en :354 pour tout `<script>` ouvrant. Donc la décision 6 du §2.1 (« exception non rattrapée → rangée visible ») et les trois issues à rangée du §19.1 (`Threw`, `Aborted`, `Refused` — dont **tous les `<script src>` de tête**) sont **silencieuses** pour un script de `<head>`. Un script de tête qui lève laisse une page inchangée sans une ligne de diagnostic. La décharge a été cherchée et n'existe pas : `grep -n 'head'` sur la spec ne rend aucune ligne déclarant l'angle mort, ni au §19, ni au §20.3, ni au §23 — alors que le §17.5 déclare nommément l'angle mort **jumeau** (`<script>` après `</html>` : « Aucune rangée n'est émise, et c'est une conséquence du canal choisi, pas un oubli »).

**Correctif.** (a) Remplacer « pour **tout** élément `<script>` » par « pour tout `<script>` **propriétaire de bloc**, c'est-à-dire descendant de `<body>` ; un `<script>` du `<head>` n'en a jamais produit (reading_mode.cpp:35-37, `block_owners()` part de `doc.body()` en :392) ». (b) **Ajouter au §19.2 la décision explicite sur les scripts de tête**, sur le patron exact du §17.5 : soit `block_owners()` gagne une passe sur `doc.head()` réservée aux `<script>` porteurs d'un `ScriptReport`, soit le §20 les déclare nommément muets. **Sans l'un des deux, la décision 6 n'est pas tenue.**

**Réserve.** « L'emplacement le plus courant des scripts en ligne » est un superlatif non sourcé : le supprimer. Le fait — `head` et `body` sont deux emplacements légaux, l'un est muet — suffit.

---

### M8 — §19.3, l.2280 : le recensement des cas cassés par le retrait de la rangée est faux dans les deux sens ✅ *(faits-2)*

**Défaut.** Le §19.3 annonce que la suppression casse « son cas `…folds_the_ignored_script_row_instead_of_losing_it` » et que « les golden de `test_web_paint_golden.cpp` doivent être repris ». Les deux moitiés sont fausses.

**Conséquence.** **Sous-compte** : trois cas assertent la présence de la rangée et passent au rouge, pas un. `web_paint_reading_mode_says_a_script_was_ignored_instead_of_hiding_it` (test_web_paint.cpp:1387) gèle la **chaîne exacte** en :1395 et finit par `CHECK(vue)` en :1410 ; `web_page_html_a_page_with_two_scripts_finishes_its_layout` (test_web_page.cpp:901) cherche « script ignor » dans la grille peinte et fait `CHECK(vue)` en :930 ; plus celui que le §19.3 nomme (:1421). La tâche 0 partirait avec un cas prévu et trois rouges. **Sur-compte** : aucun golden n'est touché — les quatre fixtures de test_web_paint_golden.cpp:145-148 sont `tests/vectors/lecture/{titres,listes,citation,emphase}.html`, aucune ne porte de `<script>`, et `grep -rln 'script' tests/golden/ tests/vectors/lecture/` rend rc=1, **aucun fichier**. Ce n'est pas anodin : le comparateur réécrit les attendus quand `UPDATE_GOLDEN` est posé (test_web_paint_golden.cpp:114-118), donc une spec qui annonce des golden à reprendre **invite à régénérer huit fichiers que rien ne devait changer**.

**Correctif.** Remplacer la phrase par le recensement réel : « trois cas assertent la présence de la rangée et doivent être repris ou supprimés — test_web_paint.cpp:1387 (qui gèle la chaîne exacte), test_web_paint.cpp:1421, test_web_page.cpp:901 (dont l'assertion de fin doit devenir la **nouvelle** rangée de diagnostic ou disparaître). **Aucun golden n'est touché** : les quatre fixtures de `tests/vectors/lecture/` ne portent pas de `<script>` — vérifié. »

**Réserves.** « Cinq sites de tests » est inexact : `grep -rn 'script ignor' tests/` rend **sept** lignes, dont trois seulement sont des assertions de présence. Deux cas assertent une **absence** et restent verts (`never_paints_the_body_of_a_script`, `ignores_a_script_that_lives_in_the_head`) — le second devenant vacuant.

---

### M9 — §17 (absent) : tout nœud créé par un script porte `SourceSpan{0,0}`, et `row_of_fragment()` le trouve donc à la rangée 0 ⚠️ *(risques, non refuté)*

**Défaut.** `DomHost::call_method("createElement")` crée le nœud avec `SourceSpan{}` (host.cpp:260), soit `{begin=0, end=0}` (node.hpp:40-44) ; `set_property("textContent")` propage la même étendue (host.cpp:208). Or `HtmlPage::row_of_fragment()` fait `if (off != paint::kNoSource && off >= sp->begin) return y;` (html_page.cpp:263).

**Conséquence.** Avec `sp->begin == 0`, la condition est vraie à la **première colonne source de la première rangée** : toute navigation `#id` vers un élément créé par script défile en haut du document au lieu de l'élément. Éteint au J2 (le constructeur d'arbre passe toujours une étendue réelle), atteignable **dès le premier script du J3**. Rendu faux qui se lit sans se remarquer : la page est bien formée, le lien répond, il défile au mauvais endroit. Le §17 recense cinq défauts du J2 rendus atteignables ; celui-ci n'y est pas, et le §17.2 ne le ferme pas (l'élément ici est **attaché**).

**Correctif.** Ajouter un §17.8 : `row_of_fragment()` rend `std::nullopt` quand `span(cible) == SourceSpan{}`, **ou** remonte au premier ancêtre portant une étendue non nulle. Cas discriminant qui asserte le **résultat**, pas le symptôme : `<p id=a>…</p><script>…créer #nav…</script>` puis `row_of_fragment("nav") != 0`. Nommer au passage la question plus large — un nœud créé par script n'a pas d'origine dans la source — à côté de la dette `col_source` du §3.2 n°4, qui parle d'autre chose.

---

## B.3 — Le langage : mécanismes manquants

### M10 — §9.4, l.815-824 : la table déclarée « close » laisse deux trous ✏️ *(es51, gravité abaissée de critique à majeur ; un des trois cas du relecteur est faux)*

**Défaut et conséquence.** (a) Aucune ligne `In` : ES5.1 §11.8.7 coerce l'opérande **gauche** de `in`, donc `({toString:f}) in o` exécute `f` (rejoué : `[true,true]`). Rien dans le document ne dit qui coerce cet opérande ni une clé calculée ; si c'est un `ToStringOp` émis par le compilateur, il faut l'écrire — et alors la colonne « raison » de `GetElem`/`SetElem` (accesseur seul) est complète ; sinon la table est incomplète, et `k in o` rendrait `false` parce que la clé devient `"[object Object]"`. (b) Aucune ligne `Call`/`CallMethod` **vers un natif C++**, alors que le §9.5 l.843-845 dit que le répartiteur y applique la coercition des arguments « avec le mécanisme du §9.4 » ; et la coercition du **receveur** n'a aucun domicile : `String.prototype.indexOf.call({toString:f},"b")` fait `ToString(this)` avant d'entrer dans le natif (rejoué : `1 true`), et `.call`/`.apply` rendent le receveur dynamique — **aucun `ToStringOp` émis à la compilation ne peut la couvrir**. Soit le natif appelle du JS (la récursion C++ que la décision 2 condamne), soit le résultat est silencieusement faux.

**Correctif.** Ajouter la ligne `In` (ou écrire la règle du `ToStringOp` systématique et corriger la colonne « raison » de `GetElem`/`SetElem`) ; ajouter une ligne `Call`/`CallMethod` vers un natif ; et faire porter à `NativeEntry` une spécification de coercition **pour `this`** en plus des arguments, appliquée par le répartiteur avec le même mécanisme de trame. Le §9 l.719-723 interdit qu'un **natif** pousse une trame, pas que le **répartiteur** le fasse : le correctif ne heurte aucun invariant.

**Réserves.** `DeleteProp` **n'entre pas** dans cette table : `[[Delete]]` (ES5.1 §8.12.7) n'appelle jamais de code utilisateur ; ce qui manque là est la même phrase que pour `in` (coercition d'une clé calculée). Deux citations glissent : `DeleteProp` est l.696 (pas 699) ; le `grep push_frame` est l.848 (l.849 est vide).

---

### M11 — §12.1, l.1186 : quatre intégrées du périmètre échappent aux deux colonnes de la règle binaire ✏️ *(es51, gravité abaissée de critique à majeur)*

**Défaut.** La règle est binaire : peut exécuter du code utilisateur → écrite en JavaScript ; sinon → natif C++. `eval` (direct et indirect), `new Function`, `Function.prototype.call` et `.apply` sont dans le périmètre déclaré (§5.1 l.398, §5.4 l.445, §20.3 l.2320-2322) et ne sont dans **aucune** des deux colonnes (l.1193-1209, lues en entier).

**Conséquence.** Elles ne peuvent pas être des natifs C++ (§9.5 ; `apply` lit en plus `length` et les index de son tableau, qui peuvent être des accesseurs — rejoué : `15 ['len',0,1]`), et elles ne peuvent pas être auto-hébergées (`apply` en ES5.1 sans `...` exige `apply` ; `eval` et `Function` exigent le compilateur). Le document ne décrit aucun troisième mécanisme, et `Completion::Kind` (l.725 : `{Normal, Throw, Interrupted, Abort}`) est **délibérément fermé** à un natif qui pousserait une trame — le commentaire l.719-723 le dit en toutes lettres. `f.apply(null, args)`, idiome omniprésent, n'a pas de forme dans cette conception ; le jalon découvrira le trou au moment de l'écrire.

**Correctif.** Écrire un §12.x « les intégrées qui poussent une trame » nommant `eval`, `Function`, `apply` et `call`, et disant qu'elles sont traitées **par le répartiteur** (`vm.cpp`) — une ligne de plus dans la table du §9.4. `bind` est déjà couvert (forme de cellule `Fun`, §6.2 l.567).

**Réserve, et elle renverse le correctif du relecteur.** **Ne pas** faire rendre un `Completion::Kind::Tailcall` à un natif : cela contredit frontalement l.719-723, c'est-à-dire l'invariant que la décision 2 achète. Et l'argument « le grep de l.849 deviendrait un garde qui ment » est faux : `push_frame` est privée de `Vm`, donc traiter ces quatre dans le répartiteur laisse le grep **exact**.

---

### M12 — §11 : rien ne borne la récursion de l'**analyseur** de motifs ✅ *(es51)*

**Défaut.** Le §11.3 l.1102-1105 pose une pile explicite pour l'**appariement** en citant `/(((((…)))))/` comme motivation, mais ne borne que le côté qui meurt en **second** : il faut d'abord compiler le motif pour l'apparier. `js::kMaxNestingDepth` = 256 est rattachée « à la récursion de l'analyseur [de script] **et** à la profondeur JSON » (l.1883) — pas au motif ; le grep de `kMaxNestingDepth` (l.469, 676, 687, 1253, 1883, 2299, 2593) confirme qu'aucune occurrence ne vise le motif.

**Conséquence.** `kMaxScriptBytes` = 1 Mio ne borne rien, parce que `new RegExp(source)` compile un motif construit **à l'exécution** (§11.6 l.1153-1154) : un motif de 10⁶ parenthèses tient dans un script de trente octets et n'est borné que par `Str::kMaxLength` = 8 Mi unités (l.1881). Le §15.1 l.1792 est au grain « un pas de retour arrière » et pour la **réactivité**, ce qui ne protège d'aucun débordement de pile C++. Un SIGSEGV — le troisième du dépôt — sur une entrée hostile de trente octets ; et le §24.6 l.2564 nomme précisément l'analyseur de motifs « la cible la plus rentable du jalon » pour le fuzzing : **il le trouvera**.

**Correctif.** Écrire au §11 une borne de profondeur pour l'analyseur de motifs — réutiliser `js::kMaxNestingDepth` = 256, dépassement → `SyntaxError` **nommée** — et élargir la colonne « ce qu'elle borne » du §16.1 à « la récursion de l'analyseur de script, la profondeur JSON, **et** la profondeur d'imbrication d'un motif ». Ajouter une borne d'entrée sur la **source du motif** (`kMaxPatternBytes`) pour `new RegExp`. Cas obligatoire : un motif de 100 000 parenthèses → refus nommé, jamais un plantage.

**Réserves.** La spec ne dit **pas** que l'analyseur de motifs est une descente récursive : le constat suppose l'implémentation. Ce qui est prouvé, c'est qu'elle **ne le borne pas et ne dit pas comment il évite le débordement**. Le repro proposé utilisait `String.prototype.repeat`, absent d'ES5.1 (voir m24) : l'écrire `new Array(1e6).join("(")`.

---

### M13 — §11.2, l.1074-1082 : les quatre points de sémantique oublient les anticipations ✅ *(es51)*

**Défaut.** Deux règles manquent, toutes deux dans la classe « plausible et faux ». (a) **Sort des captures** : ES5.1 §15.10.2.8 fait **survivre** les captures d'une anticipation positive (seule la position est restaurée) et **annule** celles d'une négative — deux comportements opposés pour deux instructions qui ne diffèrent que par un bit (`LookStart pos|neg`, l.1095). (b) **Atomicité** : une anticipation réussie est un point de non-retour, ses points de choix internes sont **jetés**. La seule phrase du document (l.1104-1105, « poussent une marque sur la même pile ») décrit la restauration, jamais la **coupure**.

**Conséquence.** Rejoué : `/(?=(a))/.exec("a")[1]` = `'a'` ; `/(?!(a))b/.exec("b")[1]` = `undefined` ; `/(?=(a|ab))\1c/.test("abc")` = `false`. Si `LookEnd` ne tronque pas la pile jusqu'à sa marque, ce dernier rend `true` — un motif rend un résultat plausible et faux, sans exception ni journal. L'atomicité est le piège classique d'un automate à pile explicite partagée.

**Correctif.** Ajouter deux points au §11.2 : « les captures d'un `(?=…)` **survivent**, celles d'un `(?!…)` sont annulées » et « une anticipation réussie est **atomique** : `LookEnd` tronque la pile de retour arrière jusqu'à sa marque ». Trois cas : les trois expressions ci-dessus.

**Réserve.** Le §24.5 l.2542-2543 vend test262 sur §15.10 entier : les tests attraperaient les trois cas. Mais la spec écrit ses quatre points frères précisément parce que la règle doit être posée avant d'être testée.

---

### M14 — §6.4, l.604-606 : « c'est la plus courte par construction » est faux ✏️ *(es51 ; les deux chiffres du relecteur ont été corrigés)*

**Défaut.** « Essayer les précisions 1 à 17 avec `snprintf("%.*g")`, garder la première dont `strtod` rend le double d'origine » n'est **pas** la plus courte représentation qu'ECMA-262 §9.8.1 exige : `%.Pg` rend le décimal à P chiffres le plus **proche**, or l'intervalle d'arrondi d'un double est asymétrique aux puissances de deux.

**Conséquence.** L'algorithme du §6.4 rend `5.9604644775390625e-8` pour 2⁻²⁴ là où la norme exige `5.960464477539063e-8` (16 chiffres, qui se relit) — les deux se relisent, les deux sont plausibles, un seul est conforme. **46 des 2 098 puissances de deux exactes (2,19 %).** Aucun des huit cas obligatoires de la l.608-609 ne le déclenche, et l'aller-retour fuzzé **ne peut pas** le voir puisqu'il ne teste que la relecture, jamais la longueur — sonde aveugle au défaut qu'elle couvre.

**Correctif.** À chaque précision p, tester les **trois** candidats à p chiffres (le mantisse correctement arrondi et ses voisins ±1 sur le dernier chiffre) ; garder le premier p pour lequel l'un des trois se relit, et parmi les candidats valides du même p, celui d'ECMA §9.8.1. Ajouter `Math.pow(2,-24)` et `Math.pow(2,-44)` aux cas obligatoires, et faire de l'aller-retour fuzzé une comparaison de **longueur** contre une recherche exhaustive de k.

**Réserves — deux chiffres du relecteur ne survivent pas.** Le dénominateur est **2 098**, pas 2 094 (le pourcentage, lui, tient). Et « ~0,07 % de doubles tirés au hasard » est **non reproductible** : 0 écart sur 999 501 motifs de bits aléatoires, 0 sur 300 000 uniformes dans [1,2), 0 sur 300 000 `ldexp(1+u,e)`, 44 écarts sur 6 003 valeurs prises aux puissances de deux **et à leurs voisins immédiats** — soit uniquement les puissances elles-mêmes. Le phénomène est **confiné aux puissances de deux exactes**. Précision utile à l'implémenteur : l'écart vient du **demi-pair de la glibc** (`%.16g` de 2⁻²⁴ rend …062) — c'est-à-dire de la phrase l.607-608 qui invoque justement la glibc comme garantie ; un algorithme bâti sur `toPrecision` (demi-supérieur d'ECMA) ne le montrerait pas.

---

## B.4 — Signatures, fabriques, ordonnancement (majoritairement non refutés)

### M15 — §14.1, l.1599 : le chemin « vérifié dans le code du J2 » appelle `DomBridge::call` avec cinq arguments et un `const char16_t*` là où le §13.1 en déclare six avec un `Str*` ⚠️

**Défaut.** §13.1 l.1359-1360 déclare `call(Vm&, ForeignRef, Str* nom, const Value* argv, size_t argc, Value& out)`. §14.1[7] écrit `DomBridge::call(pack(doc_), u"write", argv, 1, out)` : le `Vm&` manque (arité 5 contre 6) et `u"write"` est un `const char16_t[6]`, pas un `Str*` — or c'est l'internement en `Str*` qui fait que « la comparaison de clés est une comparaison de **pointeurs** » (§5.4 l.460). Le maillon [6] a le même écart : `DomBridge::get` y est montré rendant directement un `Fun`, alors que la virtuelle rend un `ForeignStatus` et écrit dans `Value& out`.

**Conséquence.** §14.1 est le **seul** endroit du document où le pont est montré en fonctionnement ; un implémenteur qui code d'après lui écrit la mauvaise signature — et le §4.5 exige justement que les signatures soient vérifiées « à la tâche qui l'introduit ».

**Correctif.** Réécrire [6] et [7] avec les signatures du §13.1 : `[6] DomBridge::get(vm, pack(doc_), atome_write, out) -> out = Value::function(Fun{…})` et `[7] DomBridge::call(vm, pack(doc_), atome_write, argv, 1, out)`, en nommant `atome_write` comme l'un des « atomes en cache » que `DomBridge::trace_roots()` trace (§10.2, source 2).

---

### M16 — §10, l.881 : aucune des neuf fabriques de `Heap` ne peut allouer le `Fun` que le pont, les natifs et `bind` exigent ⚠️

**Défaut.** §6.2 dit qu'un `Fun` porte « `Chunk*` + point d'entrée + tête de chaîne de portée, **ou** un natif, **ou** une liaison (`bind`) », et §14.1[6] en ajoute une quatrième forme (`Fun{méthode étrangère, payload, "write"}`). §10 déclare exactement neuf `new_*`, dont **une seule** pour les fonctions : `new_function(Chunk*, uint32_t, Obj*)`.

**Conséquence.** Aucun chemin déclaré pour allouer (a) un natif C++ — c'est-à-dire `Math.*`, `String.prototype.*`, **toute la colonne C++ du §12.1** ; (b) une fonction liée, alors que `bind` est dans la grammaire retenue ; (c) la méthode étrangère du §14.1[6]. `new_foreign(...)` rend un `Obj*`, pas un `Fun*`, et ne convient pas : §6.2 fait de `Value::Type::Function` « un test de type et non un test de champ » pour que `typeof` rende `"function"`. La tâche 4 et la tâche 7 découvriront la fabrique manquante en cours de route et l'inventeront chacune de leur côté.

**Correctif.** Compléter le §10 et faire correspondre le §6.2 : `Fun* new_native(const NativeEntry*, Obj* prototype);`, `Fun* new_bound(Fun* cible, Value this_lie, const Value* argv, size_t argc);`, `Fun* new_foreign_method(Foreign*, ForeignRef payload, Str* nom);`. Et **déclarer `NativeEntry`** (nommé l.843 et l.1216 sans définition) dans `native.hpp`, à côté de `kNativeCount`.

---

### M17 — §4.3, l.290 : « la seule modification de signature publique que le jalon impose au J2 » est contredite deux fois par le même document ⚠️

**Défaut.** Le document impose au moins deux autres modifications sur du code J2 livré et vert : (a) §19.2 l.2267 change la signature publique de `paint::ReadingModeBuilder::rebuild()`, aujourd'hui `Halt rebuild(const dom::Document&, uint16_t, Interrupt&, DisplayList&)` (reading_mode.hpp:67), qui gagne un `const ScriptReport&` ; (b) §12.8 l.1320 ajoute « une virtuelle sur `Page` » pour `take_log()`, c'est-à-dire une virtuelle **pure** sur l'interface publique `web/engine/page.hpp`, ce qui force `PlainTextPage` (page.hpp:193) autant que `HtmlPage`.

**Conséquence.** Ce comptage est ce qui dit au relecteur combien de surface J2 le jalon touche : c'est le paragraphe qui **décide de la taille du risque de régression**, et il est faux.

**Correctif.** Remplacer par la liste des **trois**, avec leur tâche : `make_page()`/`HtmlPage::HtmlPage()` + `engine::JsRuntime&` (tâche 11) ; `ReadingModeBuilder::rebuild()` + `const ScriptReport&` (tâche 13) ; `Page` + la virtuelle de journal **avec son implémentation dans `PlainTextPage`** (tâche à créer — aujourd'hui absente du §25.2).

---

### M18 — §5.2, l.413 : `Symbol`, `Proxy`, `Reflect`, `Map`, `Set`, `WeakMap`, `Promise` sont traités comme des erreurs d'**analyse** alors que ce sont des identifiants ⚠️

**Défaut.** La première ligne du tableau met dans un même sac des constructions syntaxiques (`class`, `function*`, `yield`, `async`, `await`, `import`, `export`, `...`, `for…of`, la destructuration) et **sept noms d'objets globaux**, et prescrit pour tous « erreur d'analyse nommée […] Le script entier ne s'exécute pas ».

**Conséquence.** Un analyseur ne peut pas refuser `Map` à l'analyse sans traiter des identifiants ordinaires comme des mots réservés : `var Map = {};` et `function Set(x){…}` — du ES5.1 parfaitement légal — cesseraient de compiler, et surtout `if (typeof Map === 'undefined') { … }`, idiome de détection de fonctionnalité, **tuerait le script entier** au lieu de prendre sa branche de repli.

**Correctif.** Couper la ligne en deux. **Syntaxe** : `class`, `function*`, `yield`, `async`, `await`, `import`, `export`, `...`, `for…of`, `{a,b} =`, `[a,b] =` → erreur d'analyse nommée. **Globaux absents** : `Symbol`, `Proxy`, `Reflect`, `Map`, `Set`, `WeakMap`, `Promise` → **non déclarés**, donc `typeof` rend `"undefined"` (comme ES5.1 l'exige) et un accès nu lève un `ReferenceError` nommé, par le mécanisme du §12.2.

---

### M19 — §25.2, l.2604 : §17.4, arbitré le 5 septembre et porté par un cas nommé, n'a de tâche dans aucune ligne ⚠️

**Défaut.** Le rebouclage de `gen` est tranché au §2.2, inscrit au §2.3, détaillé au §10.4 avec son cas `web_dom_a_slot_at_max_generation_is_retired_not_recycled` et son accesseur neuf `Document::set_gen_for_tests()` (repris au §23.4). Or la tâche 14 énumère « §17.1, §17.2, §17.3, §17.5 » — **§17.4 manque**, et aucune autre tâche ne touche `src/web/dom/mutation.cpp`.

**Conséquence.** Une décision arbitrée avec l'utilisateur, un cas et un symbole neuf n'ont pas de propriétaire dans l'ordre de construction. C'est le mode de pourrissement que le dossier du J2 documente (REPRISE-NAVIGATEUR.md:695-699).

**Correctif.** Corriger la ligne 14 en « §17.1, §17.2, §17.3, **§17.4**, §17.5, et les corrections de prose ». Vérifier au passage que `dom::kMaxTextContentBytes` (§15.2, §16.1) a lui aussi sa tâche : il modifie `collect_text()` dans `src/web/dom/host.cpp` et n'est ni l'un des six verbes de la tâche 10 ni un défaut du §17.

---

### M20 — §15.1, l.1784 : la liste « close » des cinq boucles longues omet le codec de frontière, dont la signature déclarée ne peut pas consulter `Interrupt` ⚠️

**Défaut.** §15.1 (« Il y a CINQ boucles longues […] La liste est close ») et §15.2 (« liste close ») ignorent le codec du §13.5, qui est dans `web/bind`, qui est O(n), et qui est traversé à chaque appel du pont. Ses deux signatures (l.1481-1482) ne portent pas d'`Interrupt&`.

**Conséquence.** `document.body.textContent` est borné par `dom::kMaxTextContentBytes` = 8 Mio et repasse par `to_utf16` ; `document.write(s)` est borné par `Str::kMaxLength` = 8 Mi unités et repasse par `to_utf8`, soit jusqu'à 24 Mio produits **en un seul appel, sans une consultation** — mot pour mot le défaut que §15.1 décrit pour le lexeur. Le §12.1 le manque parce que sa parade (« `Interrupt&` est dans la signature de tous les natifs ») ne couvre que les natifs, et que `to_utf8`/`to_utf16` sont des **fonctions libres**.

**Correctif.** Porter la liste à **six** et mettre l'`Interrupt&` dans les deux signatures, avec un poll par bloc (4096 unités, comme les deux balayages ajoutés à `wrap_line` par la revue finale du J1). Ajouter la ligne au §15.2 : « conversion de frontière | O(len), jusqu'à 24 Mio | bornée par `Str::kMaxLength` en amont, poll par bloc ».

**Réserve.** Le relecteur n'a vérifié que ceci : les deux signatures ne portent pas d'`Interrupt&` et aucune des deux listes closes ne les nomme. Que l'implémentation soit effectivement O(n) sans poll est une **conséquence attendue, pas une mesure**.

---

### M21 — §12.6, l.1282 : les coutures `Clock` et `RandomSource` n'ont de point d'injection dans aucun constructeur déclaré ⚠️

**Défaut.** §12.6 pose « `RealClock` est l'argument par défaut du constructeur », §12.7 en dit autant de `KernelRandom`, et §23.5 exige « un cas doit asserter que le défaut est bien l'implémentation réelle ». **Aucun constructeur déclaré du document n'a ce paramètre** : `PageBindings(WindowHeap&, dom::Document&, dom::DomHost::WriteHook)` (l.1518), `Vm(Heap&, Obj*)`, `DomBridge(js::Heap&, dom::HostObject&, dom::NodeId)`, et `Heap` construit sans argument au §18.5. « Le constructeur » n'est jamais nommé.

**Conséquence.** Aucun test ne peut poser une horloge déterministe ni une graine reproductible : ni les cas de `Date` (`getHours`, `getTimezoneOffset`, `toString`) ni la « suite reproductible » de `Math.random` promise au §12.7 ne sont écrivables, et le cas exigé par §23.5 n'a pas d'objet. Le maître impose ce patron au §15.6 et le J3 le cite ; il ne le câble pas.

**Correctif.** Nommer le constructeur et lui donner les deux paramètres à défaut : `PageBindings(WindowHeap&, dom::Document&, dom::DomHost::WriteHook, const js::Clock& = js::real_clock(), js::RandomSource& = js::kernel_random());` — les deux défauts étant des **statiques locales de fonction**, jamais des globales (§3.3). Écrire les deux cas : `web_js_the_default_clock_is_the_real_one`, `web_js_the_default_random_source_is_the_kernel_one`.

---

### M22 — §9.2, l.767 : la boucle avance `pc_` **avant** le gestionnaire, et rien ne dit qui le rembobine ⚠️

**Défaut.** Le §9.2 présente le corps de répartition comme du code littéral : `const Op op = static_cast<Op>(code_[pc_++]);`. Le §9.4 (l.812) fonde ensuite `Step::Pushed` sur « La boucle réexécute **la même instruction** au retour », et le §11.5 (l.1131-1134) fonde la sûreté de l'abandon-et-rejeu d'un appariement sur la même phrase. Or au moment où un gestionnaire rend `Pushed` ou `Interrupted`, `pc_` a déjà dépassé l'opcode **et ses opérandes**. Rien dans §9, §10.2 ou `frame.hpp` ne nomme le point de reprise : le §10.2 (l.930-931) énumère « portée, this, chunk, curseurs », et le « curseur » du §9.4 dit ce qui est fait des **arguments**, pas où reprendre.

**Conséquence.** À la passe suivante, `dispatch()` reprend à `pc_` (après l'opcode), lit un octet d'opérande comme un opcode, et le `switch` exhaustif exécute une instruction arbitraire — silencieux en Release. Même trou sur la pile d'opérandes : aucune règle n'oblige le gestionnaire à ne rien dépiler avant de s'être engagé.

**Correctif.** Poser la règle au §9.2, en une ligne : `const uint32_t pc_instr = pc_;` avant la lecture de l'opcode, et `pc_ = pc_instr;` sur les chemins `Pushed`/`Interrupted` ; **ou** `Frame` porte `uint32_t pc_reprise` et le §10.2 l'ajoute à sa liste. Ajouter la seconde moitié de l'invariant : « un gestionnaire qui peut rendre `Pushed` ou `Interrupted` ne modifie **ni `sp_` ni le contenu de `[0, sp_)`** avant d'avoir décidé », avec un cas `web_js_an_interrupted_instruction_replays_from_its_first_byte` qui interrompt en plein `CallMethod` à opérande multi-octets.

---

### M23 — §9.2/§10/§4.4, l.910 : aucun point de collecte hors de `Vm::dispatch()` ⚠️

**Défaut.** `collect()` est privée avec `friend class Vm` et « un seul appelant, dans le point de sûreté » (l.910-911), et `Heap::new_*()` ne collecte jamais (l.774-777). Aucune mémoire n'est donc récupérée en dehors de la boucle de répartition d'un script.

**Conséquence.** Avec un `js::Heap` par **fenêtre** (§4.4 l.301), tout ce qu'un document neuf alloue **avant sa première instruction** se fait sur ce tas partagé sans récupération possible : la construction de `PageBindings` (objet global, prototypes, instanciation des fonctions de l'amorce) et la compilation du script. Si l'onglet A a laissé le tas près de `kHardBytes` — majoritairement du déchet, puisque rien ne l'a collecté depuis la fin de son dernier script —, `new_object()` rend `nullptr` **pendant le constructeur** de `PageBindings` de l'onglet B, et l'objet global du nouveau document est nul. `ScriptOutcome` n'est rendu que par `run_script` : le constructeur n'a pas de canal. Le §4.4 ne nomme que le coût **inverse** (risque n°7).

**Correctif.** Deux lignes au §10 : (1) un second appelant autorisé — `friend class WindowHeap`, avec un `WindowHeap::collect_before_new_document()` appelé une fois en tête du constructeur de `PageBindings`, ce qui garde « un seul point de sûreté » vrai de l'**exécution** (la distinction que le §15.1 fait déjà pour `Interrupt`) ; (2) un canal d'échec : `PageBindings` naîtra en état dégradé, et `HtmlPage` doit rendre `ScriptOutcome::Aborted` (« tas de la fenêtre plein ») au lieu de déréférencer un global nul. Cas : deux documents, remplir le tas depuis le premier, construire le second, vérifier une rangée nommée et pas un SIGSEGV.

**Réserve, portée par le relecteur.** Le défaut ne se manifeste que si 32/64 Mio sont réellement atteints, et ces deux constantes sont déclarées **non mesurées** (§16.1).

---

### M24 — §15.3 f, l.1866 : l'ordre de destruction supposé n'est garanti par rien ⚠️

**Défaut.** La l.1866-1868 affirme que `~PageBindings()` se désinscrit « sur le `Heap` **de la fenêtre, qui lui survit** ». La chaîne de possession du §4.3 ne le garantit pas : `RendererCore` possède à la fois le `JsRuntime` et les onglets, et C++ détruit les membres dans l'**ordre inverse de déclaration**. Dans le code réel, `std::map<TabId, TabState> tabs_;` est le **deuxième** membre de `RendererCore` (renderer.hpp:202) et chaque `TabState` porte `std::unique_ptr<Page> page;` (:55).

**Conséquence.** Un membre `JsRuntime` ajouté **après** `tabs_` — la place naturelle, à côté de `loader_` (:216) ou en fin de classe — est détruit **avant** `tabs_` : `~PageBindings` appellerait `remove_root_source()`/`remove_weak_holder()` sur un `Heap` déjà détruit. Use-after-free à la fermeture de la fenêtre, invisible en Release, visible sous ASan une fois sur dix, sur un chemin qu'aucune campagne ne parcourt.

**Correctif.** Écrire la contrainte au §4.3, là où le diagramme de possession est dessiné : « `engine::JsRuntime` est déclaré **avant** `tabs_` dans `RendererCore` — l'ordre de déclaration **est** la durée de vie », avec un commentaire sur place dans `renderer.hpp` et un cas sous ASan. **Alternative plus robuste, à peser** : rendre la désinscription idempotente sur un `Heap` accédé par un jeton de génération, de sorte que l'ordre cesse d'être porteur.

---

### M25 — §10.2, l.947 : le garde par `grep` des racines persistantes est aveugle à trois formes de membre sur quatre ⚠️

**Défaut.** Le motif proposé (`js::\(Obj\|Str\|Fun\|Chunk\|Arr\|Regex\|Box\|Cell\)\* *[a-z_]*_;`, limité à `src/web/bind/`) ne reconnaît que la forme `js::Obj* x_;`. Mesuré sur un témoin de cinq membres : **une ligne trouvée sur cinq**.

**Conséquence.** Il rate (1) `js::Value global_;` — alors que `Value` porte `Cell* c_` dans son union et que c'est la forme la plus naturelle pour l'objet global que le §4.3 met dans `PageBindings` ; (2) tout **conteneur** (`std::vector<js::Obj*>`, `std::unordered_map<uint64_t, js::Obj*>`) — or le §10.2 exige lui-même de tracer « les atomes en cache » de `DomBridge`, **qui sont un conteneur** ; (3) la déclaration groupée `js::Str *a_, *b_;`. Il ne balaie pas non plus `src/web/js/`. Le §22 classe « une racine persistante oubliée » au risque n°6 en disant « la seule preuve est le mode torture **plus le garde par grep** » : cette moitié-là ne couvre qu'un quart des formes.

**Correctif.** `grep -rnE 'js::(Obj|Str|Fun|Chunk|Arr|Regex|Box|Cell|Value)\b[^;=()]*_;' src/web/js/ src/web/bind/`. Surtout : **déclarer que le grep est un filet grossier** et que la preuve réelle est le §10.3 (mode torture + ASan sur toute la campagne), pour que le §22 n°6 ne le cite pas comme une preuve. Ajouter la règle positive qui se vérifie à la relecture : « toute cellule tenue par un membre est soit tracée dans `trace_roots()`, soit derrière un `WeakHolder`, et le commentaire du membre dit lequel ».

**Réserve.** Le mode torture sous ASan reste, lui, un filet réel.

---

### M26 — §25.2/§2.2, l.2586 : 16 tâches pour un travail dont la spec chiffre elle-même une seule tâche à « un tiers du jalon » ⚠️

**Défaut.** Le §25.2 décompose en 16 tâches (0 à 15). Le §2.2 (l.99) écrit que `RegExp` est « un second moteur, **environ un tiers du jalon** » : c'est la tâche 6, une sur seize. Les deux énoncés ne peuvent pas être vrais ensemble.

**Ancrage mesuré sur le jalon précédent.** Le plan du J2 (17 064 lignes) porte **treize** tâches, et sa tâche 5 à elle seule est « le tokeniseur complet — 77 états, 2 231 entités, cinq modes de contenu » ; l'ensemble a produit 13 480 lignes dans `src/web/` et 11 886 lignes de `tests/test_web_*.cpp`. Le J3 met dans **une** tâche chacune : la machine à pile complète (4), le moteur d'expressions régulières complet (6), **toute** la bibliothèque ES5.1 avec les intégrées auto-hébergées, `JSON`, `Date`, `Math`, `console` (7), et le corpus test262 avec son harnais (8).

**Conséquence.** Le plan sera écrit sur une granularité fausse, les rapports de tâche porteront des jalons de plusieurs jours, et la revue finale — que le §25.2 exige « en tranches » — arrivera sur un delta trop gros pour être relu.

**Correctif.** (1) **Redécouper** : à la granularité du J2, ce jalon vaut 35 à 45 tâches — éclater la 4 (trames/portées, `Step::Pushed`, exceptions, point de sûreté + `kMaxSteps`), la 6 (grammaire+compilateur, machine de retour arrière+bornes, casse et `Canonicalize`, fuzz), la 7 (natifs par famille, amorce auto-hébergée+intrinsèques, `JSON`, `Date`, `console`), la 14 (un défaut du J2 par tâche). (2) **Si l'utilisateur veut deux jalons**, la coupe la plus naturelle est celle que le §25.1 dessine déjà et déclare porteuse : **J3a = tâches 0 à 8** (`web/js` seul, hermétique, `eval("1+2")` sans arbre, test262) et **J3b = tâches 9 à 15** (le pont, le point de branchement, les défauts du J2). La coupe s'auto-prouve : « si `web/js` compile et passe sa campagne alors que `web/bind` n'a pas une ligne, l'arête interdite ne peut pas avoir été creusée ». En trois : `RegExp` (tâche 6) en satellite avec ce que le §11.1 nomme comme tombant avec lui.

---

### M27 — §12.6, l.1287 : citation inventée — le maître ne dit rien de copies de `TzGuard` ✅ 🔗 *(faits-1 à mineur + cohérence à majeur ; les deux ont confirmé le fait)*

**Défaut.** §12.6 écrit « dont **le maître note qu'il en existe déjà des copies** ». Le maître mentionne `TzGuard` **une seule fois**, à sa ligne 1007 (§15.6), dans « `test_golden.cpp` en fige déjà trois (`GoldenPlatform`, `TzGuard`, `SysInfo::freeze_for_tests()`) », et ne dit rien d'une duplication. Le §15.6 lu en entier (1005-1025) et le §15.8 (1036-1055), seul autre endroit plausible, n'en parlent pas ; aucune ligne de `copie|duplic|troisième` n'est rattachable à `TzGuard`.

**Conséquence.** C'est le motif exact du défaut n° 2 du J2 — « deux citations inventées », un principe attribué à un paragraphe qui ne le porte pas — commis dans le document même qui dit vouloir ne pas le répéter (§2.1, et le §10 du dossier).

**Correctif.** Remplacer l'attribution par la **mesure**, qui rend la consigne vérifiable par une commande au lieu d'une référence : « `TzGuard` existe déjà en **deux** copies (`tests/test_golden.cpp:69`, `tests/test_session.cpp:122`), vérifié par `grep -rn "class TzGuard" tests/` : le partager, pas en écrire une troisième. »

**Réserves.** Le **fond est vrai** : les deux copies existent, « ne pas en écrire une troisième » est la bonne consigne, seule l'autorité invoquée est fausse. Elles ne sont pas « identiques » au sens strict — elles diffèrent par deux lignes vides et par `bool had_tz_ = false;` contre `bool had_tz_;` : divergence déjà commencée, ce qui **renforce** l'argument du partage mais interdit d'écrire « identiques ». Un axe classe ce constat mineur (le correctif est d'une ligne), l'autre majeur (c'est le défaut signature).

---

# C. MINEURS (34)

Format compact : **§ligne — défaut → correctif**. Les réserves des réfuteurs sont conservées.

## C.1 — Faits, chiffres, citations

**m1 — §1 l.25** ✏️ « ni l'un ni l'autre ne dit un mot de JavaScript » est littéralement faux : le §14 du J2 nomme `web/js` **deux** fois (l.1720 et l.1735 — **pas trois, et pas l.1731**, qui ne nomme pas `web/js`), et le document s'appuie deux fois sur la l.1735 (§2.1 décision 5, §2.4 innerHTML). La première moitié (le §16 du maître ne parle que de réseau et crypto) est vraie. → « le §14 du J2 nomme `web/js` mais seulement pour lui **déléguer** des verbes DOM (l.1735) et pour refuser un moteur d'expressions bâclé (l.1720), sans jamais spécifier la surface du langage ni son hors-périmètre ». L'affirmation de fond reste vraie. **Le §20 (l.2288) porte déjà la formulation atténuée : rien à y corriger.**

**m2 — §4.1 l.239 et §18.2 l.2145/2148** ✅🔗 *(faits-1 + couches)* « la moitié inverse n'existe pour **aucun** module » est faux : `("web/paint","web/html")` et `("web/html","web/paint")` sont toutes deux dans `INTERDIT` — **tools/couches.py:105 et :107**, sous leurs commentaires en regard (:104 « Le peintre ne connait pas l'analyseur », :106 « Et l'analyseur ne connait pas le peintre ») ; les l.109-112 sont autre chose (le bloc `daemon`). → « le seul précédent est `web/html` ↔ `web/paint` (couches.py:105 et :107) — et c'est ce précédent qui la rend défendable ici ». L'erreur **affaiblit** une décision qui n'en avait pas besoin.

**m3 — §12.6 l.1277** ✅ `common::Platform` n'existe pas : `src/common/platform.hpp:7` ouvre `namespace sshos {` (fermé :34) et aucun `namespace common` n'existe dans `src/`. L'argument reste juste (platform.hpp:21 porte `read_file()`). C'est l'**unique** occurrence de `common::` dans le document. → écrire `sshos::Platform` (ou « la `Platform` de `common/platform.hpp` »).

**m4 — §3.3 l.197** ✅ Dans le seul paragraphe qui fait de la vérification son argument (« Vérifiées sur ce dépôt, pas citées de mémoire », l.192), `oom_score_adj = +500` est attribué à `renderer.cpp` — où il n'est qu'un **commentaire** (:910). La valeur est `kOomSacrificial = 500` (common/oom.hpp:27), posée par `sacrifice_to_oom()` (common/oom.cpp:43) dont l'unique site d'appel est **spawn.cpp:124**, neuf lignes avant les `RLIMIT_AS`/`RLIMIT_NPROC` (:132, :133) que la puce précédente cite exactement. → remplacer par `(src/apps/browser/spawn.cpp:124, sacrifice_to_oom() ; common/oom.hpp:27 pour la valeur)`.

**m5 — §23.2 l.2427** ✏️🔗 *(faits-2 à mineur + cohérence à majeur)* « douze des quinze entrées qui attendaient le J3 » : aucun tableau ne porte quinze entrées attendant le J3 — le §3.1 en porte **seize**, toutes fermées ici, et le §15.1 du J2 en porte **treize**, dont **sept** nomment littéralement le J3 (n° 1, 3, 4, 6, 7, 8, 12 ; la n° 2 renvoie par « idem », la n° 5 par une chaîne d'orphelines). Le chiffre est **recopié** de la conception amont (notes/2026-09-03-j3-conception-retenue.md:1821) — il a donc une source, contrairement à ce que le relecteur affirmait — et le §27.2 du même document range son frère « 30 orphelines, dont 15 attendent le J3 » parmi les affirmations **fausses**, une ligne après l'avertissement du §23.1 « ne recopier aucun chiffre ». → « Le tableau du §3.1 porte **seize** coutures et le J3 leur livre à toutes un appelant de production ; le compte qui fait foi est celui des **symboles**, refait à l'ouverture du jalon par la méthode du §23.1. Ce qui reste ouvert est au §23.3. » **Ne pas écrire « neuf nommaient le J3 » : ce chiffre ne se rejoue pas.** La substance du §23.2 est exacte, et « six `HostStatus` » est juste (host.hpp:60-67).

**m6 — §17.1 l.1978** ✏️🔗 *(faits-2 + cohérence)* Le fragment `if (!mut_.alive(head_)) …` est placé dans `resume_after_script()`, qui est une méthode d'`HtmlParser` (parser.cpp:107) ; `mut_`, `head_`/`body_`, `body_open_`, `text_run_` sont des privés de `TreeBuilder` (tree_builder.hpp:205, 209, 210, 225, tous après l'unique `private:` de :173, sans `friend`). **Il ne compile pas là où la spec l'écrit.** Le risque n'est pas le plantage — le compilateur mord — mais la réponse réflexe : ajouter des accesseurs publics. → écrire « **`TreeBuilder::revalidate_open_elements()`** gagne, après la troncature de `open_` : … » (elle est déjà publique, déclarée tree_builder.hpp:129 ; définie tree_builder.cpp:160-162 ; `HtmlParser::resume_after_script()` l'appelle déjà, parser.cpp:119, et reste inchangée). **Ne pas invoquer le §7.4 du J2 à l'appui** : la phrase « Membre privé : la correction est locale à ce fichier » est dans `src/web/html/tree_builder.hpp:180` et porte sur `struct OpenElement`, pas dans la spec du J2.

**m7 — §17.7 n°4, l.2091** ✅ L'entrée exige une correction de prose **déjà faite le 1ᵉʳ septembre 2026** : le commentaire de `revalidate_open_elements()` (tree_builder.cpp:132-158) affirme aujourd'hui la **bonne** chose et se corrige explicitement (il **cite** l'ancien motif faux pour le réfuter, et conclut « AUCUN DES DEUX VERBES NE TUE UN SOUS-ARBRE »), ce qui est mot pour mot ce que mutation.cpp:365 écrit. Commit 43df4c4 du 2026-09-01, **quatre jours avant** le commit de la spec (4efef9e, 2026-09-05). → **supprimer l'entrée 4** ou la remplacer par sa vraie cible : `docs/REPRISE-NAVIGATEUR.md`, **stale à deux endroits** — la ligne du tableau du §12 (l.826) **et** l'entrée M11bis du §9 (l.412-414). ⚠️ **Défaut jumeau à corriger en même temps** : le §17.1 l.1930 **fabrique une citation** de ce commentaire (« un nœud mort AU MILIEU de la pile […] y resterait ») — le `.cpp` n'écrit jamais « y resterait », il a « la pile conserve une poignée morte EN SON MILIEU », et le fragment cité est le **début du motif réfuté**. Le « […] » soude la tête du motif faux du code à la queue d'une phrase de REPRISE:826.

**m8 — §17.7, l.2085-2103** ⚠️ La liste de sept omet deux phrases de `host.hpp` que le J3 rend fausses : (a) **host.hpp:104** « Son appelant de production est `web/bind` -> `js::Interpreter`, au J3 » — ce nom n'existe dans aucun paragraphe du J3, le §4.5 arrête `js::Vm` ; (b) **host.hpp:140-141** « son appelant de production est `HtmlPage`, au J3, qui posera `host.set_write_hook(...)` **à la construction de la page** » — c'est `bind::PageBindings` qui possède le `DomHost` (§13.6), et pas à la construction mais « à la première suspension » (§4.3, §14.2). → porter la liste à **neuf**, corriger la tâche 14, et corriger la ligne `DomHost::set_write_hook()` du tableau du §3.1, dont la colonne « appelant livré ici » doit dire `bind::PageBindings`.

**m9 — §13.7 l.1554 / §17.7** ✅ Ajouter `insertBefore(neuf, ref)` périme le paragraphe daté de la tâche 10 dans mutation.cpp:222-230 (« `p.insertBefore(x, x)` reste HORS DE PORTÉE de DomHost »), et le §17.7 ne le nomme pas. Prémisse vérifiée : les **dix** appels de `insert_before()` de `src/` passent tous `kNullNode` — `insertBefore` en serait le premier producteur de `before != kNullNode`. Dette de **prose**, pas de code : le garde `if (before == child) return true;` (mutation.cpp:234) existe et reste discriminé. → ajouter une **huitième entrée** au §17.7, **marquée conditionnelle** à la livraison du verbe (le §13.7 l.1557 désigne `insertBefore` comme la ligne à couper en cas de coupe) — sinon elle se périme en silence, exactement le défaut que l'entrée n° 5 du même §17.7 décrit pour `compact()`.

**m10 — §16.1, l.1874** ⚠️ « Neuf constantes non mesurées » compte des **lignes de tableau**, pas des constantes : `Heap::kSoftBytes`/`kHardBytes` sont deux `static constexpr size_t` distincts sur une seule ligne. Et trois constantes neuves, chacune avec sa valeur et son argument de ressource, ne sont nulle part dans le protocole : `kMaxLogLines` = 256 et `kMaxLogLineBytes` = 4096 (§12.8 l.1318), `ScriptReport::kMaxMessageBytes` = 512 (§19.2 l.2260). C'est le mode d'erreur que le §27.2 reproche au J2. Le chiffre est repris trois fois de plus (§21, §24.7, §28). → « **treize** constantes non mesurées », séparer `kSoftBytes`/`kHardBytes`, ajouter les trois lignes, propager.

## C.2 — Couches et outillage

**m11 — §4.3 l.287** ✏️🔗 *(couches à mineur + cohérence à majeur)* Si `js_` est un `std::optional<bind::PageBindings>` (ce qu'implique `js_.emplace(...)`, §14.2 l.1680), `html_page.hpp` doit inclure `bindings.hpp`, dont les membres par valeur `js::Vm`/`DomBridge` (§13.6 l.1530-1532) rendent les types de `web/js` **complets** dans `html_page.cpp` sans qu'aucun `#include` de `web/js` n'y soit écrit. **Ce n'est PAS l'arête que le §13.6 ferme** : le paragraphe est aux **l.1513-1517** (pas 1520-1525) et parle d'un **type de retour** `js::Heap&` publié par `JsRuntime`, arête d'include directe que `couches.py` voit et refuse. L'inclusion transitive n'est pas cette arête ; ce n'est même pas une arête d'include au sens de l'outil, dont le docstring (l.16-17) déclare le transitif hors de portée, et `web/engine → web/bind` est explicitement **autorisée** (§4.1 l.237). **Ce qui manque est un filet** : l'affirmation « À aucun moment `web/engine` n'écrit `js::` » n'est vérifiée par rien — ni par `couches.py`, ni par les deux `-MM` (qui ne balaient que `web/js` et `web/bind`). → ajouter au §25.3 `grep -rn '\bjs::' src/web/engine/   # -> RIEN`, **avant** d'envisager un pimpl sur `PageBindings` (qui met `js::Vm` au tas par document et ajoute une indirection sur chaque `run_script`, pour une règle que l'outil du projet ne mesure pas ainsi). *(Note : ce pimpl est aussi l'une des deux voies du M4 ; si vous le retenez là, ce constat tombe.)*

**m12 — §4.7 l.362** ✏️ L'argument qui écarte le cordon `#pragma GCC poison` — « il se contourne par une déclaration anticipée, ce qui compile proprement » — est **faux** : le poison frappe **toute** apparition de l'identifiant, déclaration comprise (mesuré : `error: attempt to use poisoned 'Document'`, rc=1). Il doit tomber ; le cordon reste rejeté par sa raison **mesurée**, qui suffit (il casse `web/bind` — reproduit sur node.hpp:19). **Le vrai angle mort à déclarer est ailleurs** : une déclaration anticipée inter-modules n'est vue **ni** par `-MM` (inclusions seules) **ni** par `couches.py` (`INCLUDE_RE`, tools/couches.py:**29** — pas 26 ; angles morts au docstring l.15-21), et le §4.3 l.282-283 s'y appuie **délibérément** (`namespace bind { class WindowHeap; }`), donc « aucune déclaration anticipée inter-modules » n'est pas une règle applicable. → l'inscrire comme **quatrième trou du §18.3**, avec sa commande de recensement (`grep -rn 'namespace .*{ *\(class\|struct\) ' src/web/js/ src/web/bind/ src/web/engine/js_runtime.hpp`) et sa sortie attendue nommée ligne par ligne.

**m13 — §18.4 l.2184** ✅ Le §18.2 nomme `web/js` **et** `web/bind` comme le trou de la boucle `daemon` (vérifié : couches.py:115-117 énumère huit modules, ni l'un ni l'autre), mais le §18.4 ne donne un témoin qu'à `web/js → daemon` ; `web/bind → daemon` n'y est pas, et ni `_js_interdit` ni `_bind_interdit` ne rattrapent une arête vers `daemon` (rejoué : les deux rendent `False`). C'est le motif que couches.py:73-86 documente comme sa propre faute passée (« `web/js`, **nommé dans le commentaire lui-même**, n'était pas dans l'énumération : `--essai` restait vert »). → ajouter `web/bind → daemon` aux témoins positifs, et passer le compte de huit à **neuf** ici, au §25.2 tâche 1 (l.2591) et au §25.3 n°1 (l.2614). **Réserve** : si la boucle est réécrite en règle comme le §18.2 le demande, les deux témoins empruntent le même chemin de code ; la valeur du second est étroite mais réelle — il attrape la retouche minimale et plausible qui consiste à garder l'énumération en y ajoutant « web/js ».

**m14 — §18.2 l.2148-2151** ✏️ Les huit paires ajoutées à `INTERDIT` sous « ⚠️ Et la moitié **inverse**, qui n'existe pour **aucun** module » sont **toutes déjà couvertes** par la seconde clause de `_js_interdit`/`_bind_interdit` écrits trois paragraphes plus haut (rejoué : les huit rendent vrai). C'est une **redondance, pas un trou** : elle ne peut rien laisser passer. Deux effets seulement : le témoin `web/paint → web/js` ressort par la **paire** (testée avant le prédicat, couches.py:257) avec la même raison, et ne prouve donc rien sur le câblage du prédicat ; et l'avertissement annonce comme manquant ce que le même paragraphe vient d'écrire. → supprimer le bloc de paires et écrire « la moitié inverse est portée par la seconde clause de chaque prédicat ». **Réserves qui démontent l'argument du relecteur** : le scénario « prédicat mort » n'est **pas** masqué — `web/js → web/html` et `web/css → web/js` ne sont couverts par aucune paire, donc un prédicat non câblé fait échouer l'épreuve sur **deux** témoins indépendants. Et **ne pas invoquer couches.py:73-86** : cette faute-là était une énumération déguisée en règle, donc un **trou** ; ici c'est un sous-ensemble strict, donc une redondance.

**m15 — §25.3 n°3, l.2624** ✅ La commande attribue les constructeurs globaux par le **nom du symbole**, pas par le fichier objet : `nm archive.a` imprime le nom du membre sur une ligne **séparée**, que le premier `grep _GLOBAL__sub_I_` jette ; le second `grep -E 'js|bind'` teste donc le nom **manglé**. Conséquence vivante : `src/common/net.cpp:121` définit `Fd bind_abstract(...)` — un ctor global dans cette TU produirait un symbole contenant « bind » et **attribué au J3**. Et l'attribution par nom de membre est de toute façon impossible : `ar` ne garde que le basename, et l'archive contient **déjà** des doublons (`host.cpp.o`, `parser.cpp.o`, sur 84 membres). → passer par le répertoire d'objets, forme que le §4.7 **l.381** emploie déjà : `nm build-release/CMakeFiles/sshos_core.dir/src/web/{js,bind}/*.o | grep _GLOBAL__sub_I_   # -> VIDE`, avec une garde de non-vacuité. **Réserve honnête, confirmée** : pour une TU ordinaire de `sshos::web::js::`, le nom manglé contient `2js` et la commande **fonctionnerait** — le sens (a) du constat est faible. À noter aussi : l'archive porte aujourd'hui **zéro** `_GLOBAL__sub_I_`, donc la commande est verte pour une raison qui n'a rien à voir avec son filtre. Les trois formes que la spec propose (§6.3, §12.3 l.1231) produisent bien zéro ctor global — vérifié.

**m16 — §18.5 l.2203** ⚠️ Le cas d'ouverture du module, « littéralement » le critère du §18.5, écrit `js::is_number(...)` et `js::as_number(...)` — **ni l'un ni l'autre n'est déclaré** dans le document : §6.1 déclare `as_number()` comme **méthode** de `Value` (l.517) et n'expose comme fonctions libres que `strict_equals`, `to_boolean`, `to_int32`, `to_uint32`, en écrivant explicitement « IL N'EXISTE PAS DE `to_number(const Value&)` NI DE `to_string(const Value&)` LIBRES ». Même famille : `kOpCount`/`kNativeCount` (§23.4 l.2461-2462, là où §6.3 déclare `Op::kCount`), `BoxClass` (l.884), `NativeEntry`, `RegexProgram` (l.883), et `WindowHeap` — type de **paramètre** de `PageBindings` (l.1518), source de racines (§10.2) et compilateur de l'amorce (§12.3), dont la classe n'est déclarée **nulle part**. → écrire le cas avec la surface déclarée (`c.value.type() == js::Type::Number`, `c.value.as_number()`) et ajouter au §6.3/§10/§13.6 les déclarations des cinq symboles manquants.

**m17 — §4.5 l.316 / §8 l.679 / §15.1 l.1790** ⚠️ Le §4.5 interdit `next()` « comme méthode publique de classe exportée » ; le §8 et le §15.1 livrent `js::Lexer::next()`. Deux `next()` publics existent déjà dans `web/html` (input_stream.hpp:55, tokenizer.hpp:167) : `js::Lexer::next()` serait le troisième, et un futur retrait d'appelant sur l'un des trois resterait invisible à `balayage.py`. La commande n°7 (l.2640) ne cherche même pas `next(`. → renommer (`jeton_suivant()` ou `scan()`) et ajouter `\|::next(` à la n°7 ; **ou** retirer `next()` de la liste d'interdits en disant pourquoi — mais les deux ne peuvent pas rester.

## C.3 — ES5.1

**m18 — §5.2 l.414-419 / §12.2 l.1223** ✏️🔗 *(es51 à mineur + cohérence à majeur)* Le mécanisme du refus nommé est borné à « chaque nom **d'ES5.1** non implémenté », mais ses deux seuls exemples — `String.prototype.normalize`, `Array.prototype.find` — sont des ajouts d'**ES2015** (ES5.1 §15.4.4 et §15.5.4 sont des listes closes). Sous la spec telle qu'écrite, `[].find(f)` rendrait précisément le `undefined is not a function` que le paragraphe promet d'empêcher. Et « ES5.1 complet » (décision 1, **l.88** — pas l.87) rend le domaine nominalement **vide**. → soit élargir le domaine et le dire (« et chaque nom d'ES2015+ fréquemment détecté »), soit donner la **liste explicite**. Coût à écrire au §20 : pour un nom d'ES5.1 réellement absent, le stub qui lève casse la détection de fonctionnalité (`if (String.prototype.trim)` répond vrai puis lève). **Réserves** : le relecteur se contredisait sur ce dernier point — si `find` est hors domaine, le polyfill **s'installe** ; `trim` est un exemple valide, `find` non. L'angle de l'axe cohérence reste ouvert et mérite d'être tranché explicitement : sous la lecture **large**, `'find' in Array.prototype` devient vrai, ce qui est un **écart délibéré** que le §20.1 (« il n'y en a que trois », l.2294) ne liste pas — si cette branche est choisie, « trois » doit devenir « quatre ».

**m19 — §11** ✏️ Deux règles de casse que `i` impose au-delà du caractère ne sont écrites nulle part et ne comptent pas parmi les « quatre points » du §11.2 : (a) une **rétro-référence** doit `Canonicalize` **à l'appariement** — son texte est une donnée d'exécution, donc contrairement à une classe elle ne peut pas être repliée à la compilation (`/(a)\1/i.test("aA") === true`) ; (b) sous `i`, `NotClass` est le complément de la **fermeture** par `Canonicalize`, pas de la classe brute (`/[^a]/i.test("A") === false`). → écrire les deux règles. **Réserves qui font tomber le titre du relecteur** : le §11.3 n'affirme **pas** que le jeu d'instructions exprime la grammaire (« la liste est close » n'apparaît qu'au §9.4 l.815 et au §15.1 l.1784) ; et le programme porte ses drapeaux (§6.2 l.568), donc un `Backref` qui consulte le drapeau `i` l'exprime **sans opcode neuf** — `BackrefCI` est une option de style, pas une nécessité.

**m20 — §11.2 l.1067-1070** ✅ La grammaire des classes est résumée en six mots et il manque `ClassEscape`, distinct d'`AtomEscape` : dans une classe, `\b` vaut **U+0008**, alors que la spec range `\b` dans les assertions (l.1067) et ne le mentionne jamais ailleurs. Manquent aussi : `[]` ne matche **rien** (et `[^]` matche tout) — un compilateur naïf en fait « n'importe quel caractère » ; `[b-a]` est une `SyntaxError` (§15.10.2.15) ; et une classe est un ensemble, donc l'ordre de ses membres n'a aucun effet, ce qui la distingue de l'alternance **ordonnée** que le point 3 (l.1080) prend soin d'écrire. → étendre la ligne des classes ; test262 §15.10 (vendu au §24.5) couvrira les motifs, mais la règle doit être écrite avant d'être testée.

**m21 — §11.7 l.1160** ✅ La table de casse générée fera rater les deux clauses qui distinguent `Canonicalize` d'un `toUpperCase` : (a) « si `ch` ≥ 128 et que son majuscule est < 128, rendre `ch` inchangé » — sans elle U+212A (Kelvin) et U+017F (s long) se replient sur `K`/`S` et `/k/i.test("K")` rend `true` là où la norme exige `false` ; (b) un majuscule de **plus d'une unité de code** est rejeté (`ß` reste `ß`, `/ß/i` ne matche pas `"SS"`). Cette seconde vient des mappings **inconditionnels** de SpecialCasing — c'est-à-dire de la table même que le §11.7 fait générer —, alors que le §11.7 ne met hors périmètre que les **conditionnels**. → écrire les deux clauses, avec les cas `/k/i.test("K") === false` et `/ß/i.test("SS") === false` **à côté** du cas positif `/é/i.test("É") === true`, qui seul laisserait passer les deux. **Réserve** : le §11.7 cite `Canonicalize` par son numéro de section, ce qui en importe les étapes par référence ; le manque est que la spec ne prévient pas du piège que sa propre table fabrique — et qu'un repli de `K` serait un **quatrième écart non déclaré** contre « il n'y en a que trois » (l.2293-2294).

**m22 — §11.6 l.1155** ✅ `lastIndex` est décrite « propriété ordinaire, accessible en écriture […] pas un champ caché » et la phrase s'arrête là. ES5.1 §15.10.7.5 la définit `{writable:true, enumerable:false, **configurable:false**}`, et c'est le dernier attribut qui porte tout le poids : sans lui, `Object.defineProperty(re,"lastIndex",{get:f})` est légal et `RegExp.prototype.exec` — rangé en C++ (l.1207) — doit lire un **accesseur JavaScript**, faisant tomber le §9.5 sans qu'aucun garde ne le signale. Plus généralement : les **attributs** des propriétés intégrées ne sont écrits nulle part (grep `configurable` → l.400 et l.565 seulement, jamais appliqué à une propriété nommée). → écrire l'attribut au §11.6 avec sa raison, et ajouter au §12 un tableau des attributs porteurs (`lastIndex`, `prototype` d'une fonction, `length` d'une fonction, `length` d'un tableau) avec un cas par ligne. **À décharge** : c'est parce que `f.prototype` est non configurable qu'`InstanceOf` peut légitimement rester hors de la table close du §9.4.

**m23 — §12.1 l.1208 et §12.1 (colonnes)** ✅ Trois intégrées d'ES5.1 qui appellent du JavaScript sont mal rangées : (a) `Date.prototype.toJSON` (§15.9.5.44) lit et **appelle** `this.toISOString`, remplaçable — or `Date.prototype.*` est rangé en bloc en C++ ; (b) `Object.prototype.toLocaleString` appelle `this.toString()` et n'est dans **aucune** colonne ; (c) `Error.prototype.toString` lit `this.name`/`this.message`, qui peuvent être des accesseurs — et `Error.prototype` n'apparaît **nulle part** dans les 2 724 lignes, alors que le §19.1 l.2223 fait du message d'une exception non rattrapée une **rangée visible**. → déplacer `toJSON` (« `Date.prototype.*` SAUF `toJSON` »), ajouter les deux autres, et **écrire au §19.1 comment le message est obtenu** : soit sans appeler `toString` (lecture brute de `name`/`message` si descripteur de donnée, chaîne de repli sinon), soit par le mécanisme de trame du §9.4 — mais **jamais depuis un natif**.

**m24 — §12.1 l.1217 et §15.1 l.1791** ✏️🔗 *(trois axes : es51, cohérence, risques)* La même liste d'exemples est recopiée deux fois, et deux de ses quatre témoins ne portent pas la règle : `Array.prototype.join` est rangé dans la colonne **JavaScript** vingt lignes plus haut (l.1196), donc ce n'est pas « un natif qui boucle » ; et `String.prototype.repeat` **n'existe pas dans ES5.1** (§15.5.4) — ce n'est ni un natif du jalon ni une méthode du périmètre, et par la règle du §5.2 elle devrait être une entrée du refus nommé. Le §15.1 déclare sa liste **close** : une liste close illustrée par des exemples faux ne permet pas de vérifier qu'elle l'est. → remplacer par des natifs réellement du jalon et réellement bouclants (`String.prototype.{indexOf, toUpperCase, trim}`, `encodeURIComponent`, le sérialiseur de chaîne de `JSON.stringify`, la concaténation de l'opcode `Add`), et **corriger les deux occurrences ensemble** sans quoi le défaut durcit une troisième fois. **Réserve** : `split` reste défendable pour sa forme à **séparateur chaîne** (seule la forme à motif est en JavaScript, l.1197, et la colonne C++ l.1204 se termine par « … »).

**m25 — §12.1 l.1208** ✅ Renvoi faux dans la table qui sert à trancher où va chaque intégrée : « `Date.prototype.*` | §12.5 » — le §12.5 est `JSON` (l.1250), `Date` est le §12.6 (l.1262). Ironie vérifiée : le §2.1 l.83-84 rappelle que « deux citations inventées » ont été produites au J2 par des renvois recopiés sans être ouverts. → §12.5 → §12.6. **Parenthèse mise à l'épreuve et tenue** : sur toutes les références internes `§N.M` du document, aucune autre ne pointe une section inexistante ; les seules non résolues visent le maître ou ECMA-262.

**m26 — §9.4 l.821** ✅ L'ordre de coercition des comparaisons relationnelles n'est écrit nulle part : `<` est rangé sous `ToPrimitive` sans dire dans quel ordre. ES5.1 §11.8.2 définit `a > b` comme `b < a` avec `LeftFirst = false`, et §11.8.5 étape 2 **inverse alors** l'ordre des `ToPrimitive` pour que l'ordre observable reste celui de la **source**. L'implémentation évidente (« `>` est `<` avec les opérandes échangés ») produit l'ordre inverse. Rejoué : `A > B` laisse `['A','B']`, `C <= D` laisse `['C','D']`. Aucun plantage, aucune exception : un effet de bord dans le mauvais ordre. → ajouter à la ligne `ToPrimitive` : « l'ordre de coercition suit toujours la **source**, jamais l'ordre des opérandes après échange », avec un cas.

**m27 — §6.4 l.605** ✅ Le seuil haut est décalé d'un cran : « notation exponentielle **au-delà de** 10²¹ » exclut 10²¹, qui s'écrit pourtant `1e+21` (alors que `String(1e20)` rend `100000000000000000000`). ECMA §9.8.1 passe en exponentiel dès que n > 21, et pour 1e21 on a n = 22. Le seuil **bas** est juste tel qu'écrit. → « exponentielle **à partir de** 10²¹ et strictement en deçà de 10⁻⁶ », ou mieux : « exponentiel si n > 21 ou n ≤ −6, où 10^(n−1) ≤ |m| < 10^n ». Préciser aussi que l'exposant s'écrit **sans zéro de remplissage** (`1e-7`, pas `1e-07` que rend `%g` — vérifié en glibc). **Réserve** : le cas obligatoire `1e21` (l.608) attrape le défaut à l'implémentation ; c'est la phrase que l'implémenteur lit qui est fausse.

**m28 — §6.1 l.483-539** ✏️ L'extrait ne compile pas tel qu'écrit : **6 erreurs**, toutes sur `Str`, `Obj`, `Fun` nommés aux l.510-512 et l.518-520 sans être déclarés, alors que la l.482 annonce « FEUILLE : n'inclut que `<cstdint>` ». → ajouter `class Str; class Obj; class Fun;` en tête. L'extrait du §13.1 (l.1357-1362) nomme de même `Vm`, `Str`, `Value` sans déclaration : trois déclarations anticipées suffisent **là aussi**. **Réserve qui fait tomber la partie porteuse du constat** : un paramètre **par valeur** de type incomplet est licite dans une **déclaration**, virtuelle pure comprise (mesuré, rc=0) — donc `foreign.hpp` n'a **pas** à inclure `value.hpp`, et l'ordre des fichiers du §4.6 n'est **pas** contraint.

**m29 — §6.1 l.505/529** ✅ `constexpr Value() = default;` compile comme déclaration mais ne peut pas produire une constante : le membre variant anonyme de la l.529 n'a aucun initialisateur, et `constexpr Value v{};` est refusé par g++ 15.2 sous les drapeaux du projet (« refers to an incompletely initialized variable ») — or le commentaire `// undefined` de la l.505 invite exactement à cette écriture. → donner un initialisateur au membre variant (`Cell* c_ = nullptr;` comme premier membre), **ou** écrire que la seule voie constante est la fabrique. **Réserves rejouées** : `constexpr Value c = Value::undefined();` est **accepté** — la restriction ne mord que sur l'initialisation directe, et un seul compilateur a été éprouvé. Et les tables que le constat invoque comme victimes ne le sont **pas aujourd'hui** : les trois formes que la spec propose réellement ne contiennent aucune `Value`. La morsure est **prospective**, à écrire comme telle.

**m30 — §20.2 l.2313** ✏️ La matérialisation paresseuse d'`arguments` (« seulement si le corps mentionne `arguments` ») ne se compose pas avec la promesse d'`eval` direct du §5.4 l.445-446 : dans `function f(a){ return eval("arguments[0]"); }` le corps ne porte aucun **jeton d'identifiant** `arguments` (l'occurrence est dans un littéral de chaîne), l'objet n'est pas construit, et l'eval lève un `ReferenceError` là où la norme rend 1 (rejoué : node rend 42). Même problème sous `with`. → matérialiser aussi si le corps contient un **appel direct à `eval`** (parade standard, conservatrice, vérifiable à la compilation de la fonction) ; si la parade est refusée, l'écart rejoint la liste du §20.1, qui passe de trois à quatre. **Réserve** : l'écart est **bruyant**, pas silencieux — §19.1 l.2223 en fait une rangée visible avec message et ligne ; seul `typeof arguments` dans l'eval serait muet. Et §24.5 l.2543-2544 vend test262 sur les deux zones en cause.

## C.4 — Renvois, ordonnancement, oracles

**m31 — §5.2 l.415 et §10.5 l.1002** ✅ Deux renvois **vivants** pointent au mauvais paragraphe : l'interdiction des expandos est au **§13.3** (l.1434, « Décision : les propriétés d'expansion sur un enveloppeur de nœud sont INTERDITES au J3 »), pas au §13.4 (l.1452, « La conversion, et la coercition qui n'est PAS dans le pont »). Comme ils désignent un paragraphe qui **existe**, aucune élimination mécanique de renvoi mort ne les verra. → `(§13.4)` → `(§13.3)` aux deux lignes.

**m32 — §16.3 l.1899** ✏️ Le titre (« Trois mesures qui doivent être faites **avant** que le plan ne se fige ») est **insatisfaisable** pour la mesure n° 2 : la pause de `Heap::collect()` ne peut pas se mesurer avant la tâche 2, qui livre le tas. Et le §25.2 tâche 15 range « Les mesures du §16 » en **dernier**, après la revue finale. → trancher : mesures n° 1 et n° 3 **faisables aujourd'hui** sur le seul J2 (`InputStream::write_at_insertion_point()` input_stream.hpp:118, `kMaxWrittenBytes` :139, `DomHost::property_names()` host.cpp:83) — à faire avant l'écriture du plan et à inscrire dans le §16.3 lui-même, avec le protocole du §16.2 ; mesure n° 2 à ranger dans la **tâche 2**, à côté du mode torture, en retirant « avant que le plan ne se fige » de son cas. **Réserve** : « Les mesures du §16 » est **ambigu** et se lit tout aussi bien comme les neuf constantes du §16.1 (lecture qu'appuient §24.7 l.2572 et §26 question 6 l.2661) — sous cette lecture il n'y a pas de contradiction d'ordonnancement mais une **omission** : les trois mesures du §16.3 n'ont alors aucune tâche du tout.

**m33 — §13.7 l.1563 / §24.4** ⚠️ Le §13.7 confie à O7 la couverture de `document.currentScript`, `console` et `window`. Mais `console` et `window` sont des propriétés de l'**objet global**, pas de l'enveloppeur de document : elles ne traversent jamais `js::Foreign::get`, donc O7 — défini comme une équivalence sur `DomBridge` contre un faux hôte — **ne peut structurellement pas les voir**. Et `document.currentScript`, qui passe bien par le pont, **contredit** le second sens d'O7 tel qu'il est écrit (« pour un nom hors de l'union des tables annoncées, `NoSuchProperty` ») : elle doit répondre autre chose tout en étant hors de l'union. → scinder : `console`/`window` relèvent d'un cas de `web/bind` sur l'objet global (`web_bind_the_global_carries_console_and_window`) ; pour `currentScript`, écrire au §24.4 l'exception nommée (« l'union des noms d'O7 est celle des deux tables de l'hôte **plus** la liste close des noms ajoutés par le pont, et cette liste est `{currentScript}` »). Préciser au passage où vit `currentScript` : un membre `NodeId` de `DomBridge` intercepté dans `get`, jamais une propriété propre posée sur l'enveloppeur, que la table **faible** du §10.5 évaporerait.

**m34 — §13.7 l.1559 et §24.2 l.2511** ✏️ Étendre les deux tables de `DomHost` casse **deux** cas O5 écrits à la main, que rien ne planifie : (a) `web_host_a_declared_property_is_writable_or_says_why` (tests/test_web_host.cpp:138) boucle sur `property_names(n)` pour un `n` incluant le nœud `Document` et exige `Ok|NotWritable` ; dès que `body`/`head` sont annoncés, `set_property` tombe dans `if (name != "textContent") return NoSuchProperty;` (host.cpp:153) et le CHECK de la l.146 échoue ; (b) `web_host_every_announced_method_answers_ok` (:121) exige `Ok` avec les arguments d'`args_valides()` (:70), qui rend `{}` pour tout nom inconnu — `getElementById`, `createTextNode`, `insertBefore`, `removeAttribute` recevraient **zéro** argument et rendraient `WrongType`. → ajouter au §13.7 une ligne « ce que la tâche 10 doit reprendre dans tests/test_web_host.cpp », sur le patron du §19.3 : `set_property` gagne `body`/`head` dans la branche `NotWritable` (l'affectation ES5.1 non stricte devient alors silencieuse au lieu de lever le message d'expando du §13.3, qui serait faux) ; `args_valides()` gagne quatre entrées. **Réserves** : le troisième cas du relecteur **tombe** (`head` sur un arbre-fixture sans `<head>` : rendre `HostNull{}`+`Ok` **passe** — c'est une contrainte d'implémentation, pas une rupture) ; et « la spec affirme le contraire » **tombe aussi** — les l.1559 et 2511 ne promettent que la couverture du **fuzzeur**, ce qui est exact. Ce qui manque est la **liste nommée** des retouches, pas une affirmation fausse.

---

# D. Ce qui doit être corrigé AVANT la relecture utilisateur

Critère retenu : **corrige avant** tout ce qui ferait arbitrer l'utilisateur sur une prémisse fausse, approuver un mécanisme qui n'existe pas, ou croire à une garantie que la commande de vérification ne délivre pas. Le reste peut attendre l'écriture du plan.

### D.1 — Impératif (le document ne peut pas être relu utilement sans ces corrections)

**Les six critiques** : C1, C2, C3, C4, C5, C6.

**Les mécanismes absents** — l'utilisateur ne peut pas arbitrer une conception dont un morceau n'a pas de forme : M10 (`in` + coercition du receveur), M11 (`eval`/`Function`/`apply`/`call` — écrire le §12.x), M12 (borne de l'analyseur de motifs), M13 (anticipations), M16 (les trois fabriques de `Fun` manquantes), M20 (le codec de frontière dans la liste close), M21 (point d'injection de `Clock`/`RandomSource`), M22 (rembobinage de `pc_`), M23 (point de collecte hors `dispatch()`).

**Les gardes qui mentiraient**, parce que la spec les **vend** comme la preuve du jalon : M1, M2, M3, M4, M5, M6, M25.

**Le canal de diagnostic** — la décision 6 du §2.1 est arbitrée : M7, M8, M9.

**Les faits qui dimensionnent la décision** : M17 (le nombre de signatures J2 touchées = la taille du risque de régression), M19 (§17.4 sans tâche), M26 (**la granularité et la coupe J3a/J3b : c'est un arbitrage à poser devant l'utilisateur, pas une correction**), M27 (citation inventée — le défaut n° 2 du J2, dans le document qui dit ne pas le répéter), M18 (`Map`/`Set` en erreur d'analyse : la décision de périmètre est fausse telle qu'écrite).

**Les mineurs qui trompent la lecture même** (correction d'une ligne chacun, coût nul, bénéfice immédiat) : m1, m2, m3, m4, m5, m18, m25, m27, m31, m32.

### D.2 — Peut attendre l'écriture du plan

- **Placement et forme du code** : m6, m9, m28, m29 (le compilateur mord au premier essai ; le risque est le réflexe, à noter dans le plan).
- **Prose du J2 à corriger** : m7, m8, m34 (listes nommées de retouches, à porter dans les tâches 10 et 14).
- **Affinages d'outillage** : m11, m12, m13, m14, m15, m16, m17 (tous des commandes ou des déclarations que la tâche 1 et la tâche 3 traiteront).
- **Règles ES5.1 fines à écrire dans le plan avec leurs cas** : m19, m20, m21, m22, m23, m24, m26, m30.
- **Oracles** : m33.
- **Comptage** : m10 (treize constantes) — à refaire au moment où le §16 est ordonnancé.

---

# E. Ce que cette revue N'A PAS couvert

**Rien n'a été compilé ni exécuté du dépôt.** Aucun `make`, aucune suite de tests, aucun binaire de `src/`, aucune sonde, aucun démon. Les seuls programmes compilés sont des témoins écrits par les relecteurs dans `/var/tmp`, sans dépendance au dépôt. **Toute affirmation « ce cas deviendrait rouge » est lue dans le texte des assertions, jamais mesurée.**

**`src/web/js` et `src/web/bind` n'existent pas.** Tout ce que la spec dit du code à écrire est invérifiable par construction. Les constats sur les §§6-13, 15-16, 20-24 portent sur la **cohérence interne** des signatures et des listes écrites dans le document, jamais sur un comportement mesuré. Deux conséquences précises : (i) les commandes n° 2 et n° 7 du §25.3 n'ont pas pu être éprouvées ; (ii) le constat M4 et le constat m11 reposent sur ce qu'un membre **par valeur** force en C++, pas sur ce que le code fini contiendra — si `PageBindings` devient un pimpl, m11 disparaît (vérifié).

**ECMA-262 5.1 n'a jamais été ouvert.** Aucune copie dans le dépôt, pas de réseau. **Tous les numéros de paragraphe ES5.1 de ce rapport viennent de la mémoire du relecteur, pas d'une lecture.** Ce qui a été prouvé, c'est le **comportement**, avec Node v20.20.0, chaque constat portant une commande rejouable. Deux limites : (a) Node implémente ES2015+, donc il ne prouve pas ce que dit ES5.1, seulement que le comportement n'a pas changé depuis ; (b) Node implémente l'**Annexe B**, donc il accepte `/a{/`, `/]/`, `/(?=a)*/`, `/\d-x/` et `\10` que la grammaire stricte du §15.10 refuse — **ces cinq-là n'ont donc pas été transformés en constats**, faute de pouvoir trancher ce que le J3 vise (la grammaire stricte que le §11.2 annonce, ou le web réel). **C'est une question ouverte, signalée sans être chiffrée.**

**Les chiffres mesurés que la spec recopie du dépôt ont été confirmés comme transcriptions fidèles, jamais comme mesures justes** : 1 855 cas au vert, 38,6 s, « 560 Ko → 48 s », 3 423,1 ms / 200 090 012 pas, 1 347 redémarrages, 94 512 ms, « 100 000 niveaux tue le processus », les deux tables de mesure de `kFeedSlice`. Le `grep '^TEST('` compte bien 1 855 ; que la suite soit verte n'a pas été vérifié.

**Outils partiellement exercés.** `couches.py --essai`/`--strict` a été lancé par trois axes (rc=0, cinq témoins positifs, une seule exemption) — mais **un quatrième axe n'a pas pu le lancer** (commande refusée par le classifieur de permissions ; il n'a vérifié que la présence des mécanismes dans le source). `balayage.py` complet dépasse 120 s : un axe a **réimplémenté** son index et son `compte()` en important son module plutôt que d'attendre ; **les chiffres de collisions du constat M5 viennent de cette réimplémentation, pas de la sortie officielle de l'outil** (les neuf sites de déclaration, eux, ont été rouverts un à un). `atteignabilite.py` n'a **jamais** été lancé (il reconfigure et recompile). `nm` sur `libsshos_core.a` rend **zéro** `_GLOBAL__sub_I_` aujourd'hui : la commande n° 3 n'a pu être éprouvée que contre des témoins synthétiques.

**Un axe travaille sous `ugrep`, pas GNU grep.** Ses motifs sont élémentaires, mais il demande qu'un tiers rejoue sous GNU grep ses constats fondés sur des motifs `grep` (M3, M5, m15).

**Les citations de la spec maîtresse ont été couvertes inégalement.** Les §5, §6.6, §13, §14.3, §15.6, §15.8 et §16 ont été ouverts et vérifiés **exacts, verbatim**, par deux axes. Un troisième axe n'a ouvert **aucun** d'entre eux et le déclare : le bloc cité au §4.1 et la citation du §6.6 au §4.4 ne sont pas vérifiés **par lui**. Le dépôt a déjà livré deux citations inventées : ce n'est pas un point à laisser tomber. Aucun axe n'a vérifié les renvois à ECMA-262.

**Les renvois internes.** Environ trente-cinq des ~180 renvois `§N.M` ont été ouverts à la main ; un script les a tous résolus contre les titres et **aucun ne pointe une section inexistante**, mais seuls deux renvois **vivants-et-faux** ont été trouvés (m25, m31) — il peut en rester.

**Dix-neuf des soixante-sept constats n'ont jamais été refutés** (1 critique — C6 —, 13 majeurs — M15 à M26 sauf M17… précisément M15, M16, M17, M18, M19, M20, M21, M22, M23, M24, M25, M26 et la moitié cohérence de C5 —, 5 mineurs : m8, m10, m16, m17, m33). Ils n'ont que l'autorité de leur relecteur. Leurs preuves sont rejouables ; personne ne les a rejouées.

**Constats envisagés et écartés faute de preuve solide, pour qu'on ne les cherche pas deux fois** : la table d'enveloppeurs faible (§10.5) contre les atomes forts de `DomBridge` (§13.2) est **cohérente** ; l'auto-enregistrement de `WindowHeap` auprès du `Heap` qu'elle possède **tient** ; `script_element_` n'est **pas** une cinquième poignée en cache dangereuse (tree_builder.cpp:398 la remet à `kNullNode`) ; « une quinzaine » d'intégrées à rappel en vaut 18, ce qui est couvert par « une quinzaine » ; la commande n° 5 du §25.3 attrape bien `heap_.collect()` (soupçon **retiré** plutôt que laissé durcir).

**Deux observations qui ne sont pas des défauts de la spec, signalées pour ne pas les perdre** : (1) `web_html_parser_a_resume_without_a_suspension_changes_nothing` (tests/test_web_html.cpp:2068) prétend discriminer la garde `!suspended_` alors que `pop_insertion_point()` est lui-même gardé (input_stream.cpp:79) — le cas resterait vert sans la garde, ce qui **confirme** l'affirmation du §3.2 (« deux gardes non discriminées ») et infirme le commentaire de parser.cpp:111 ; c'est un défaut du **code du J2**. (2) La docstring de `refus()` (tools/couches.py:239-243) annonce « L'ORDRE DES TROIS TESTS » alors que la fonction en porte **quatre** — dérive de l'**outil**, pas de la spec, mais la tâche 1 la touchera. (3) `grep -rn "web/html" src/web/bind/` (commande n° 5) rend aujourd'hui une **erreur rc=2** « No such file or directory », pas « RIEN » : à savoir avant de lire la sortie.

---

# F. Jugement

**Non — la spec n'est pas prête pour la relecture utilisateur : six défauts critiques et neuf mécanismes manquants font que l'utilisateur arbitrerait sur des garanties que les commandes du §25.3 ne délivrent pas (trois d'entre elles seraient vertes sans rien mesurer) et sur des décisions — la coercition du pont, `eval`/`apply`, la nature d'un maillon de portée — dont le document ne décrit aucune forme ; le corps de la conception est solide et la plupart des correctifs sont locaux et déjà rédigés ci-dessus, mais ils doivent être appliqués avant, pas après.**
