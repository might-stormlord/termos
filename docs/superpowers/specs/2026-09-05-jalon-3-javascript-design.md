# termos — Jalon 3 du navigateur : le moteur JavaScript, et la page qui se modifie elle-même

**Date :** 5 septembre 2026
**Statut :** conception rédigée le 5 septembre, **révisée le 6 septembre** après une revue adversariale
à treize agents (`docs/superpowers/notes/2026-09-06-revue-spec-j3.md`) — **en attente de relecture
utilisateur**, rien n'est implémenté
**Spec de référence :** `docs/superpowers/specs/2026-08-21-navigateur-design.md` (document maître)
**Spec du jalon précédent :** `docs/superpowers/specs/2026-08-23-jalon-2-navigateur-design.md`
**Socle :** jalons 1 et 2 livrés, branche `main` au commit `7344409`, **1 855 cas de test** au vert
en Release (relevé le 5 septembre 2026, `0 en echec, 0 assertions echouees`)
**Conception amont :** `docs/superpowers/notes/2026-09-03-j3-conception-retenue.md` — trois
conceptions indépendantes, neuf jugements adversariaux, une synthèse vérifiée contre le code réel
**Gabarit :** la spec du J2, elle-même sur `docs/superpowers/specs/2026-08-11-jalon-2-wm-design.md`

---

## 1. Objet

Le document maître fixe la carte des modules (son §5), la thèse « JavaScript dès la première
ligne du DOM » (son §3.4), la feuille de route (son §13) et la stratégie de vérification (son
§15). Ces sections
sont validées et **ne sont pas rouvertes ici**. Ce document fait cinq choses :

1. fixer le **périmètre exact** du jalon 3 — y compris **la surface précise du langage**, ce
   qu'aucun document amont ne fait, et **son propre hors-périmètre** : le §16 du maître ne parle
   que de réseau et de crypto ; le §14 de la spec du J2 nomme `web/js` deux fois, mais seulement
   pour lui **déléguer** des verbes DOM et pour refuser un moteur d'expressions bâclé — **aucun
   des deux ne spécifie la surface du langage ni son hors-périmètre** ;
2. spécifier les **interfaces nouvelles** : les valeurs, le tas, la machine à pile, l'interface
   étrangère, le pont, le rapport de script ;
3. nommer le **point de branchement** — `HtmlPage::layout()` — et prouver, ligne à ligne, que la
   fenêtre de réentrance du tokeniseur ne s'élargit pas d'une instruction ;
4. lister les **défauts du J2 que ce jalon rend atteignables**, et qui doivent donc être corrigés
   *dedans* ;
5. arrêter la **stratégie de test**, l'**ordre de construction** et les **bornes à mesurer**.

Tout ce qui n'est pas contredit ici reste régi par le document maître. En cas de désaccord entre
les deux, c'est le document maître qui fait foi, et la divergence est un défaut de ce document à
corriger.

### Sortie visible attendue

Le §13 du maître la formule ainsi : **« la même page *modifiée par son propre script*, en direct.
Chaque couture du J2 a désormais un appelant. »** Concrètement, à la fin du jalon, un `.html`
local qui contient

```html
<body><p>avant</p><script>
  var p = document.createElement('p');
  p.textContent = 'ajouté par le script';
  document.body.appendChild(p);
  document.write('<p>écrit pendant l’analyse</p>');
</script><p>après</p></body>
```

se lit avec **quatre** paragraphes, dans l'ordre `avant`, `ajouté par le script`, `écrit pendant
l'analyse`, `après` — le troisième parce que le script a écrit **dans le flux, au point
d'insertion**, et que le tokeniseur a repris derrière lui.

### ⚠️ À dire à l'ouverture du jalon, pas à sa clôture

Le §13 du maître porte la consigne en toutes lettres (*« à dire avant, pas après »*), et elle
mord ici plus fort qu'au J2 :

- **Il n'y a toujours ni couleur, ni image, ni feuille de style, ni mise en page.** Une page
  réelle s'affiche toujours en mode lecture, en noir et blanc.
- **Il n'y a pas de réseau avant le J5a**, donc **`<script src="…">` ne s'exécute pas** — il
  produit un refus **nommé**, visible dans la page. Or sur le web réel, la quasi-totalité des
  scripts sont externes. **Le J3 fait tourner les scripts *en ligne*, pas les scripts du web.**
  Un site ouvert à la fin du J3 se comportera comme un site dont on aurait bloqué tous les
  scripts, avec une ligne de diagnostic à chaque `<script src>`.
- **Il n'y a pas d'événements** (décision 5) : pas de `onclick`, pas de `addEventListener`, pas
  de minuteries. Un script s'exécute **pendant l'analyse**, une fois, et c'est tout.
- **Un `<script>` placé après `</html>` ne s'exécute pas** — le huitième chemin de sortie du
  tokeniseur (§17.5). Le J3 le **compte** et le rend visible aux tests ; il ne le corrige pas.

Ce qui change vraiment, et qui est le vrai produit du jalon : **toutes les coutures posées à
vide au J2 acquièrent un appelant de production**, et le sous-système cesse d'être un plan.

---

## 2. Périmètre

### 2.1 Les six décisions de l'utilisateur, acquises avant cette conception

Elles viennent de lui. **La raison compte autant que la décision** : la recopier sans elle est le
défaut qui a produit deux citations inventées au J2.

| # | Décision | Raison, telle qu'elle a été donnée |
|---|---|---|
| 1 | **ES5.1 complet**, plus `let`/`const`, fonctions fléchées, gabarits de chaîne | ces quatre-là coûtent peu dans l'analyseur et rendent un script lisible ; classes, générateurs et `async` coûtent cher et ne servent pas à muter un DOM |
| 2 | **Machine à pile sur bytecode**, pas d'interprète d'arbre | un seul point de consultation d'`Interrupt` dans la boucle de répartition, donc l'interruption est *structurelle* ; et la pile est **explicite**, donc une expression profonde ne peut pas faire déborder la pile C++. Le J2 a eu **deux SIGSEGV par récursion**, tous deux corrigés par une pile explicite |
| 3 | **Marquage-balayage précis, monde arrêté** | le comptage de références fuit dès la première fermeture qui capture son propre élément, et la fuite est invisible jusqu'à ce que `RLIMIT_AS` tue le moteur. Le monde arrêté ne coûte rien : aucun fil n'est permis de toute façon |
| 4 | **Chaînes UTF-16 en interne**, conversion à la frontière | `'é'.length === 1` et une paire de substitution vaut 2, comme la norme l'exige ; l'alternative divergerait en silence |
| 5 | **Pas d'événements DOM au J3** | les deux specs se contredisaient — le maître les place au J7, la spec du J2 les promettait au J3 — et **le maître gagne** |
| 6 | **Diagnostics** : exception non rattrapée → **rangée visible dans la page** ; `console.log` → **journal du moteur, borné** | même mécanisme que « ⟨script ignoré⟩ » du J2, aucun message de fil neuf ; sans borne, une boucle qui journalise détruit le mode lecture |

### 2.2 Les quatre arbitrages tranchés le 5 septembre 2026

| Question | Tranchée | Ce que ça implique |
|---|---|---|
| **`RegExp` dedans ou dehors** — c'est un second moteur, environ un tiers du jalon | **DEDANS**, avec `JSON` et `Date` | Consigne de l'utilisateur : *« le but ici n'est pas l'économie mais le meilleur code possible »*. La recommandation inverse reposait **uniquement** sur le coût ; l'argument tombe. Le retour arrière catastrophique cesse d'être une raison d'exclure et devient une **contrainte de conception** : §11. ⚠️ **Construit en SATELLITE** (tranché le 6 septembre, §25.1) : `web/js/regex` est un module feuille, il a son propre plan et démarre en parallèle — mais **le J3 ne se clôt pas sans lui**, faute de quoi `replace`/`split`/`match` seraient livrées dans une demi-version que le §11.1 refuse |
| **Le mode strict** | **Directive reconnue, sémantique NON appliquée** | `"use strict"` est parsé et ignoré. C'est un écart silencieux, donc il est **écrit** au §20 plutôt que découvert au J5a |
| **Le `<script>` après `</html>`** (huitième chemin de sortie, `tb_stopped_`) | **Compter au J3, corriger au J5a** | Un compteur `HtmlParser::scripts_dropped_after_html_for_tests()` et un cas qui le mesure. L'issue « ne plus arrêter le constructeur d'arbre sur `</html>` » change la sortie de **milliers** de cas html5lib et ne peut pas se juger sans les rejouer |
| **Le rebouclage de `gen`** | **Le correctif de trois lignes** | À `gen == UINT32_MAX`, le créneau n'est pas rendu à `free_`. Un créneau perdu sur quatre milliards, et l'affirmation « une enveloppe périmée n'est JAMAIS servie pour un nœud neuf » devient vraie pour toujours |

⚠️ **Une hypothèse, prise faute de question posée, et qui doit être confirmée à la relecture** :
`Date` couvre l'**heure locale** (`getHours`, `getTimezoneOffset`, `toString`) via la
bibliothèque C, pas seulement UTC. Aucune base de fuseaux n'est embarquée : le fuseau vient de
l'environnement du processus moteur. §12.6 dit ce que ça coûte et comment les tests restent
déterministes.

### 2.3 Dans le jalon

| Domaine | Contenu |
|---|---|
| **`src/web/js/`** — le langage seul | valeurs et cellules · chaînes UTF-16 et internement · tas marqué-balayé · lexeur · analyseur descendant · compilateur vers bytecode · machine à pile · portées · exceptions · `RegExp` (compilateur de motifs + machine de retour arrière) · bibliothèque standard ES5.1 · interface étrangère `Foreign` · couture d'horloge et couture d'aléa |
| **`src/web/bind/`** — le pont | `DomBridge` (l'implémentation de `js::Foreign` au-dessus de `dom::HostObject`) · table d'enveloppeurs faible · conversions `js::Value ↔ dom::HostValue` · codec de frontière UTF-8 ↔ UTF-16 · `PageBindings` (objet global, `document`, `console`, `window`, journal borné) |
| **`src/web/paint/script_report.hpp`** | le canal de diagnostic hors DOM, en-tête **feuille** |
| **`src/web/engine/html_page.cpp`** | la branche de reprise, le crochet d'écriture, le rapport de script, le gel du redémarrage d'encodage |
| **`src/web/dom/host.cpp`** | six verbes neufs : les propriétés `document.body` et `document.head` ; les méthodes `getElementById`, `createTextNode`, `insertBefore`, `removeAttribute` |
| **Défauts du J2 rendus atteignables** | revalidation de `open_` par la **liaison** · poignées en cache testées avec `alive()` · appartenance à l'arbre dans `element_by_id()` · `Mutation::kMaxDepth` · rebouclage de `gen` · quatre corrections de prose |
| **Outillage** | règles `web/js` / `web/bind` dans `tools/couches.py` (**des règles, pas des paires**), balayage de `tests/`, normalisation des `..`, preuve d'herméticité par `g++ -MM` |
| **Oracles** | **O6** (couverture d'opcodes et de natifs) et **O7** (équivalence de l'interface étrangère), en plus de l'extension d'O5 |

### 2.4 Hors du jalon, et pourquoi

| Écarté | Raison | Rendez-vous |
|---|---|---|
| Classes, générateurs, `async`/`await`, modules, `Proxy`, `Symbol`, destructuration, `for…of`, itérateurs | décision 1 | jamais promis |
| **Sémantique** du mode strict | arbitrage du 5 septembre | non daté |
| Événements, `addEventListener`, attributs `on*`, `setTimeout`, `requestAnimationFrame` | décision 5, et le maître les place au J7 | **J7** |
| `<script src>` exécuté | aucun réseau avant le J5a. **Refus nommé**, pas un silence | J5a |
| `innerHTML` (lecture et écriture) | exige l'**analyse de fragment** (un morceau entier de l'algorithme HTML) côté écriture et la **sérialisation** côté lecture. La forme propre est un second crochet posé par `HtmlPage`, jumeau de `WriteHook` — elle s'écrit avec son producteur, pas avant. ⚠️ **La spec du J2 le reportait « au J3 » : ce document le repousse au J4, et c'est un rétrécissement de périmètre qui doit être vu** | **J4** |
| **`getElementsByTagName`, `childNodes`, `querySelector`** | ⚠️ **Ils ne peuvent pas rendre leur résultat.** `dom::HostValue` est
`std::variant<HostUndefined, HostNull, bool, double, std::string, NodeId>` : **aucune alternative de liste**. Ajouter un `std::vector<NodeId>` pour un seul verbe est exactement l'improvisation que §21 annonce comme une réécriture du J4 (`get_index`/`set_index`/`length` sur `Foreign`). `getElementById` couvre le critère du jalon et rend un `NodeId`, que le variant exprime. **Refus nommé** | J4, avec toute la famille d'accès indexé |
| `classList` | sucre sur `getAttribute`/`setAttribute`, et **une classe ne veut rien dire avant la cascade**. L'ajouter au J3 serait de la surface non exercée | J4 |
| `element.attributes` | son marqueur au J2 annonce « lecteur de production au J3 » ; `getAttribute`/`setAttribute` couvrent le critère. Le paragraphe est **corrigé**, pas retiré : son lecteur devient `for (k in el.style)`, à la cascade | J4 |
| Ramasse-miettes de **nœuds DOM** orphelins | §10.6 : hors de portée du protocole d'objet hôte du J2, et un GC JS qui détruirait les nœuds non référencés **effacerait la page** | J4 |
| Propriétés d'expansion sur un enveloppeur de nœud (`n.mon_champ = 1`) | la table d'enveloppeurs est **faible** : un expando s'évaporerait au premier balayage, sans exception ni journal. **Refus nommé** | J7 |
| `document.open()`, `document.close()`, `document.cookie`, `location`, `navigator`, `XMLHttpRequest`, `fetch`, stockage | hors périmètre du langage et du DOM du jalon | J5a / J7 |

---

## 3. Ce que le jalon 2 fournit, et ce qui manque

### 3.1 Les coutures posées à vide, et l'appelant que le J3 leur donne

Le J2 a livré, **sans aucun appelant de production**, tout le nécessaire pour brancher un moteur.
C'est le « défaut signature du projet » assumé par écrit, et le J3 est le jalon qui le solde.

| Couture du J2 | Ce qu'elle attend | Appelant livré ici |
|---|---|---|
| `dom::DomHost` — **la classe entière**, vtable comprise | un porteur | `bind::PageBindings::host_`, membre |
| Les cinq virtuelles de `dom::HostObject` | une répartition **dynamique** | `bind::DomBridge`, qui ne tient qu'un `dom::HostObject&` |
| `DomHost::set_write_hook()` | un crochet | `HtmlPage`, à la première suspension |
| `HtmlParser::document_write()` | un écrivain | le crochet ci-dessus |
| `InputStream::write_at_insertion_point()` | idem | `HtmlParser::document_write()` |
| `HtmlParser::suspended()` | un lecteur **non cérémoniel** | la **condition** de la branche de reprise de `layout()` |
| `HtmlParser::pending_script()` / `TreeBuilder::pending_script()` | un consommateur | `HtmlPage::lancer_ou_reprendre()` |
| `PendingScript::element` | un lecteur | `HtmlPage::note_script_outcome()` → `ScriptReport` |
| `PendingScript::src` | un lecteur | `run_script(..., ps.src, ...)` → refus **nommé** |
| `Mutation::destroy()` | un appelant | `set_property("textContent")` sur un Element |
| `Mutation::set_data()` | un appelant | `set_property("textContent")` sur Text/Comment |
| `Mutation::insert_before(before != kNullNode)` — une **valeur** sans producteur | un producteur | `insertBefore(a, b)` |
| `Document::head()` / `element_by_id()` | un second appelant | `document.head`, `getElementById` |
| `collect_text()` | un appelant | `document.body.textContent` |
| Les six `HostStatus` | un traducteur | `bind::map_status()`, `switch` exhaustif |
| `WriteOutcome::Quota` | un producteur | `document.write` en boucle — **et c'est ce qui rend `kMaxWrittenBytes` mesurable pour la première fois** |

### 3.2 Les dettes que le J2 lègue, nommément

1. **`kMaxWrittenBytes` = 8 Mio, non mesuré et non mesurable au J2** faute de producteur. Le J3
   le rend mesurable, donc **il doit être mesuré**. ⚠️ `written_` n'est **jamais** remis à zéro :
   le quota est **cumulatif sur la vie de l'`InputStream`** — et `restart_with()` fait
   `parser_.emplace(...)`, donc un redémarrage d'encodage **remet le quota à zéro**. À dire avant
   de citer le chiffre.
2. **Deux gardes non discriminées** — `!suspended_` dans `resume_after_script()`, `in_pump_` dans
   `document_write()` — dont l'inatteignabilité tient à ce qu'aucun script ne tourne. Le J3 peut
   les rendre atteignables ; ce serait le meilleur résultat possible.
3. **`Mutation::remove_attribute()` coupée au J2**, la spec du J2 portant la consigne exacte
   (§15, ligne 1794) : *« deux lignes, aucun contrat propre : ni cycle, ni détachement, ni ordre
   […] ne coûte rien à écrire au J3 **avec** son appelant »*. **Le J3 l'écrit, et son appelant
   est `element.removeAttribute(nom)`** — le seul cas du jalon où une orpheline est fermée en
   écrivant le code manquant plutôt qu'en lui trouvant un consommateur. Vérifié : le symbole
   n'existe **nulle part** dans `src/` ni `tests/` aujourd'hui.
4. **Dette `col_source`** (mélange flux / texte résolu) : exigible **avant la sélection du J4**,
   inchangée par ce jalon.
5. **Borne quadratique subsistante dans `close_open()`** : 560 Ko → 48 s, budget cédant vers
   1,1 Mo. Arrêtable et préexistante ; ce jalon n'y touche pas et ne l'aggrave pas.
6. **Le huitième chemin de sortie** (`tb_stopped_`) : §17.5.

### 3.3 Les quatre contraintes mécaniques qui commandent tout le reste

Vérifiées sur ce dépôt, pas citées de mémoire.

- ⚠️ **`RLIMIT_NPROC = 0` interdit TOUT FIL** (`src/apps/browser/spawn.cpp:133`). Aucun
  ramasse-miettes concurrent, aucun compilateur d'arrière-plan, aucune tâche différée n'est
  possible. Le monde arrêté n'est pas un choix de facilité : c'est le **seul** choix.
- ⚠️ **`RLIMIT_AS`** borne l'espace d'adressage du moteur, et `oom_score_adj = +500`
  (posé par `sacrifice_to_oom()`, `src/apps/browser/spawn.cpp:124` ; valeur
  `kOomSacrificial`, `common/oom.hpp:27`) fait qu'une allocation non bornée tue **le moteur**, pas le bureau. Tout ce
  qui grossit doit charger un plafond **explicite** — y compris les conteneurs C++ qui vivent
  hors du tas JS.
- ⚠️ **Aucun constructeur global dans `src/web/`** : `CMakeLists.txt` fait
  `file(GLOB_RECURSE CORE_SOURCES … src/*.cpp)`, donc **tout** `src/**/*.cpp` entre dans
  `libsshos_core.a`, **liée dans le démon**. Un `std::vector` ou un `std::unordered_map` à portée
  de fichier s'exécuterait **au démarrage du bureau**. Toutes les tables sont `inline constexpr`
  ou des statiques locales de fonction.
- **Le moteur a le droit de bloquer, pas de cesser de répondre aux gestes.** Sans écho d'`in_seq`
  pendant 10 s, la bande « Attendre / Arrêter » sort. **Jamais de tuerie automatique.**

Et une contrainte d'architecture, qui n'est pas mécanique mais qui a le même statut :
**un moteur par fenêtre, N onglets dedans** (§6.6 du maître). Le `js::Heap` appartient donc à la
**fenêtre** ; l'objet global et la `js::Vm` appartiennent au **document**.

---

## 4. Architecture

### 4.1 Les deux modules neufs, et les arêtes qui portent tout le poids

```
src/web/js/     le langage SEUL   — n'inclut RIEN de web/ sauf web/engine/interrupt.hpp
src/web/bind/   le pont           — LE SEUL module qui inclue à la fois web/js et web/dom
```

Le §5 du maître pose la règle, et elle n'est pas négociable :

> **`web/js` ne connaît pas `web/dom`.** Le langage reste hermétique : `eval("1+2")` se teste
> sans arbre, sans réseau, sans processus. Le pont est `web/bind`, seul à inclure les deux.

Le J3 ajoute **quatre arêtes** et **deux tables d'en-têtes**, toutes déclarées dans
`tools/couches.py` sous forme de **règles**, jamais de paires (§18) :

| Arête | Statut | Raison |
|---|---|---|
| `web/js → web/engine` | **restreinte à `interrupt.hpp`** | le moteur doit consulter `Interrupt`. Sans la restriction, un `#include "web/engine/html_page.hpp"` amènerait `web/html/parser.hpp` et `HtmlParser` deviendrait un type complet dans `web/js` |
| `web/bind → web/engine` | **restreinte à `interrupt.hpp`** | idem, et c'est **la même vérification** : `html_page.hpp` inclut `parser.hpp`, donc la paire seule ne suffirait pas |
| `web/bind → web/html` | **INTERDITE** | c'est elle qui garantit que le pont ne pilote pas l'analyseur |
| `web/engine → web/bind` | **autorisée, et seul `web/engine` l'a** | le pilote unique |
| `→ web/js` | **autorisée pour `web/bind` seul** | y compris pour `web/engine` et `web/renderer` |
| `web/{dom,html,paint,text} → web/{js,bind}` | **INTERDITES**, moitié inverse | portée par la **seconde clause** de chaque prédicat du §18.2, pas par des paires. Le seul précédent de moitié inverse dans l'outil est `web/html` ↔ `web/paint` (`couches.py:105` et `:107`), et c'est lui qui la rend défendable ici |
| `<hors web/> → web/*` | **INTERDITE par RÈGLE**, sauf liste blanche | mesuré le 6 septembre : **onze** couches de `src/` ne sont nommées par aucune règle de `couches.py`, dans aucun sens — `app, apps, client, common, input, main.cpp, pty, render, shell, vt, wm`. `common/` et `render/` sont les deux que `web/` traverse **réellement** aujourd'hui (`render/` par sept fichiers, dont `wire.hpp:13-14`). Le chemin à deux sauts `web/js → render/cell.hpp → web/dom/node.hpp` est donc **autorisé**, pas **emprunté** : aucun fichier de `render/`, `input/` ni `common/` n'inclut `web/` aujourd'hui. Liste blanche : `apps/browser → {web/wire, web/url}` et **`main.cpp → web/renderer`** (sans elle `--strict` passe au rouge). Le filet transitif réel reste la preuve `-MM` du §4.7 |

### 4.2 ⚠️ La signature que le J2 annonce trois fois et qui NE PEUT PAS S'ÉCRIRE

`tree_builder.hpp`, `parser.hpp` et `html_page.cpp` annoncent tous les trois la forme
`bind::run_script(host_, parser_.pending_script())`. **Elle creuse l'arête `web/bind → web/html`**,
puisque `PendingScript` est un type de `web/html`. La forme retenue est donc :

```cpp
[[nodiscard]] ScriptOutcome run_script(std::string_view utf8, std::string_view src_attr,
                                       dom::NodeId element, Interrupt& in);
```

C'est **`HtmlPage`** — dans `web/engine`, qui voit les deux — qui déballe le `PendingScript`.
Conséquence heureuse : `PendingScript::element` gagne son lecteur dans `web/engine` (la rangée de
diagnostic), et le pont reste libre de toute préoccupation de présentation. **Les trois
commentaires du J2 doivent être corrigés** (§17.7).

### 4.3 Qui possède quoi

```
RendererCore (web/renderer)  ── possède ──>  engine::JsRuntime      (UN par FENÊTRE)
                                                  │ pimpl
                                                  └─> bind::WindowHeap ─> js::Heap
                                                        │                 + le Chunk d'amorce
                                                        │                   (§12.3), partagé
                                                        └─ c'est ELLE qui compile l'amorce :
                                                           JsRuntime ne peut pas nommer un Chunk

HtmlPage (web/engine)  ── référence ──>  engine::JsRuntime&
     │
     └── possède, À LA PREMIÈRE SUSPENSION ──> bind::PageBindings   (UN par DOCUMENT)
                                                    ├─ dom::DomHost   host_
                                                    ├─ js::Vm         vm_
                                                    ├─ objet global
                                                    └─ bind::DomBridge pont_
```

⚠️ **`engine::JsRuntime` n'est pas une couche de blanchiment.** `web/renderer` ne peut nommer ni
`web/bind` ni `web/js` (§4.1), et le tas de la fenêtre doit bien vivre quelque part au-dessus des
onglets. `JsRuntime` porte **la durée de vie** du tas de la fenêtre et de l'amorce que `WindowHeap`
compile une fois pour toute la fenêtre (§12.3) — c'est ce qui lui donne une raison d'être plutôt
qu'un rôle de passe-plat. Sa forme est un pimpl : `js_runtime.hpp` déclare
`namespace bind { class WindowHeap; }` et tient un `std::unique_ptr`, l'inclusion vit dans le
`.cpp`. **`renderer.hpp` ne voit alors aucun symbole de `web/js` ni de `web/bind`.**

`HtmlPage` demande à `JsRuntime` un `bind::WindowHeap&` — un type de `web/bind`, qu'il **a** le
droit de nommer — et le passe à `PageBindings`. **À aucun moment `web/engine` n'écrit `js::`.**
⚠️ **Cette phrase n'est vérifiée ni par `couches.py` ni par les deux `-MM`**, qui ne balaient que
`web/js` et `web/bind` : `html_page.hpp` inclura `bindings.hpp`, dont les membres par valeur rendent
les types de `web/js` complets **par transitivité** — ce que l'outil déclare hors de sa portée. Son
filet est la commande n° 9 du §25.3 (`grep -rn '\bjs::' src/web/engine/` → RIEN).

⚠️ **TROIS modifications de signature publique sur du code J2 livré**, pas une — c'est ce compte
qui dit la taille du risque de régression :

| Modification | Ce qu'elle touche | Tâche (§25.2) |
|---|---|---|
| `make_page()` et `HtmlPage::HtmlPage()` gagnent `engine::JsRuntime&` | `renderer.cpp` (`apply_response`), tous les cas qui construisent une `HtmlPage` | 20 |
| `ReadingModeBuilder::rebuild()` gagne `const ScriptReport&` (§19.2) | `html_page.cpp`, les cas du mode lecture | 22 |
| `Page` gagne une **virtuelle pure** de journal (§12.8) | **`PlainTextPage` aussi**, qui doit l'implémenter (vide) | 20 |

⚠️ **L'ORDRE DE DÉCLARATION DANS `RendererCore` EST LA DURÉE DE VIE.** `~PageBindings()` se
désinscrit du `Heap` de la fenêtre (§15.3 f) ; or `tabs_` est aujourd'hui le **deuxième** membre de
`RendererCore` (`renderer.hpp:202`) et C++ détruit les membres dans l'ordre **inverse** de
déclaration. Un `JsRuntime` déclaré **après** `tabs_` — la place naturelle, à côté de `loader_` —
serait détruit **avant** les pages, et chaque `~PageBindings` écrirait dans un tas libéré : UAF à
la fermeture de la fenêtre, invisible en Release. **`engine::JsRuntime` est déclaré AVANT `tabs_`**,
avec un commentaire sur place qui dit pourquoi, et un cas sous ASan qui ferme une fenêtre portant
deux documents scriptés.

### 4.4 ⚠️ « Un moteur par fenêtre » : ce que le maître dit, et ce qu'il ne dit pas

Le §6.6 du maître, ouvert et relu : *« un moteur avec sa pile TLS, son cache DNS, son pot à
biscuits et ses décodeurs ne l'est pas — et ces états **doivent** être partagés entre onglets
d'une même fenêtre »*. **Il nomme TLS, le DNS, les biscuits et les décodeurs. Il ne dit pas un
mot du tas JavaScript.** « Le tas JS est partagé entre onglets » est donc une **décision de ce
document**, pas une citation, et elle s'assume comme telle :

- **Retenu : un `js::Heap` par fenêtre.** Le plafond mémoire est alors celui de la **fenêtre**,
  ce qui est plus serré que huit plafonds indépendants sous `oom_score_adj = +500` ; et le
  registre de `RootSource` que la conception exige de toute façon pour le pont rend le partage
  presque gratuit.
- **Coût, nommé** : une collecte déclenchée par l'onglet A doit tracer les racines de l'onglet B.
  Si `Vm::dispatch()` appelait `collect_garbage()` avec **ses seules** racines, les objets de B seraient
  balayés pendant que A tourne — un SIGSEGV dans un onglet **qui n'a pas de script en cours**,
  non reproductible. C'est le risque n° 7 du §22, et il a son cas dédié.
- **L'alternative, si un jour le coût dépasse le gain** : un `Heap` par document. Elle simplifie
  le ramassage et ne coûte qu'un plafond par onglet. Rien dans les signatures publiques ne
  l'interdit — c'est `JsRuntime` qui change de contenu, pas ses appelants.

### 4.5 ⚠️ Contrainte de NOMMAGE imposée par l'outillage

`tools/balayage.py` indexe par nom **NU**, sans portée : c'est ainsi que `Page::text_in_range` a
disparu de sa liste au J2, un homonyme avec appelant existant ailleurs. Sont donc **interdits**
dans `web/js` et `web/bind` : `Parser`, `run()`, `layout()`, `next()` comme méthode publique de
classe exportée, et tout nom déjà porté par un autre module.

⚠️ **La première rédaction de cette spec violait elle-même la règle neuf fois** (revue du
6 septembre) : `kind()`, `type()`, `cell()`, `data()`, `at()`, `collect()`, `valid()`, `get()`,
`set()` sont tous déjà déclarés **et appelés en production** ailleurs (`job.hpp`, `document.hpp`,
`modes.hpp`, `parser.hpp`, `screen.hpp`, `menu.hpp`, `node.hpp`). Livrés sans appelant, ils
seraient **invisibles** à `balayage.py` — le mécanisme exact de `Page::text_in_range`. **Renommés
dans tout ce document**, et chaque nom de remplacement vérifié à zéro occurrence dans `src/` :

| Interdit | Retenu |
|---|---|
| `Cell::kind()` | `Cell::cell_kind()` |
| `Value::type()` | `Value::js_type()` |
| `Value::cell()` | `Value::as_cell()` |
| `Str::data()` / `Str::at()` | `Str::units()` / `Str::unit_at()` |
| `Heap::collect()` | `Heap::collect_garbage()` |
| `ForeignRef::valid()` | `ForeignRef::is_set()` |
| `Foreign::get()` / `set()` / `call()` / `enumerate()` | `foreign_get()` / `foreign_set()` / `foreign_call()` / `foreign_enumerate()` |
| `Lexer::next()` | `Lexer::jeton_suivant()` |

La commande n° 7 du §25.3 est réécrite **dans le bon sens** : elle cherche les noms publics neufs
dans le **reste** de `src/`, pas les noms interdits dans les modules neufs.

Noms retenus : `js::Lexer`, `js::AstParser`, `js::Compiler::compile()`, `js::Vm::dispatch()`,
`js::Vm::eval()`, `js::Heap`, `js::Regex`, `js::RegexProgram`, `bind::DomBridge`,
`bind::PageBindings::run_script()`, `bind::WindowHeap`, `engine::JsRuntime`. **Chacun est unique
dans tout `src/` — à vérifier par `grep` à la tâche qui l'introduit, pas à la revue finale.**

### 4.6 Les fichiers du jalon

```
src/web/js/     value.hpp/.cpp      string.hpp/.cpp     object.hpp/.cpp
                heap.hpp/.cpp       opcode.hpp          chunk.hpp/.cpp
                lexer.hpp/.cpp      ast.hpp             ast_parser.hpp/.cpp
                compiler.hpp/.cpp   vm.hpp/.cpp         frame.hpp
                native.hpp/.cpp     builtins_boot.hpp/.cpp   (la source d'amorce)
                regex.hpp/.cpp      regex_compile.cpp   regex_exec.cpp
                number.hpp/.cpp     (ToString/ToNumber des doubles, ECMA-262 §9)
                clock.hpp/.cpp      random.hpp/.cpp     foreign.hpp
                js.hpp              (façade : le SEUL en-tête que les tests incluent)
src/web/bind/   dom_bridge.hpp/.cpp convert.hpp/.cpp    text.hpp/.cpp
                bindings.hpp/.cpp   window_heap.hpp/.cpp
src/web/paint/  script_report.hpp                        (FEUILLE)
src/web/engine/ js_runtime.hpp/.cpp
tests/          test_web_js.cpp        test_web_js_lexer.cpp    test_web_js_vm.cpp
                test_web_js_gc.cpp     test_web_js_regex.cpp    test_web_js_builtins.cpp
                test_web_js_fuzz.cpp   test_web_js_bench.cpp    test_web_bind.cpp
```

⚠️ **Tests À PLAT dans `tests/`.** Vérifié : `file(GLOB TEST_SOURCES … tests/test_*.cpp)` **n'est
pas récursif**, contrairement au `GLOB_RECURSE` de `src/`. Un `tests/js/test_x.cpp` serait ignoré
**en silence**. `CMakeLists.txt` reste intouchable : ces fichiers y entrent par le glob existant.

### 4.7 La preuve d'herméticité, et pourquoi ce n'est ni un `grep` ni une ligne de shell

Trois propositions ont été éprouvées, deux échouent :

- une **liste de paires** ne prouve rien de transitif ;
- un `grep -rn '#include "' src/web/js/` est une discipline humaine, hors de `--strict`, et
  **aveugle aux orthographes** `./`, `//`, `web/./` ;
- ⚠️ un **cordon `#pragma GCC poison`** est **mesuré cassé** : avec
  `pur.hpp = { #pragma GCC poison NodeId HostValue Document Mutation }`, l'inclusion de
  `web/dom/host.hpp` échoue sur `src/web/dom/node.hpp:19:8: error: attempt to use poisoned
  'NodeId'` — c'est-à-dire sur la **définition** du type. Dès qu'un en-tête de `web/js` porte le
  cordon, **`web/bind` ne compile plus**, soit le seul module que le cordon existe pour servir.
  (La première rédaction ajoutait qu'il « se contourne par une déclaration anticipée » : **faux**,
  le poison frappe aussi une déclaration — mesuré par la revue. La raison mesurée suffit.)

**La preuve retenue est celle du compilateur** — `g++ -MM` rend la clôture transitive exacte,
immune à l'orthographe, aux gabarits et aux modules que le J4 ajoutera.

⚠️ **Mais la première rédaction l'écrivait en une ligne de shell, et cette ligne avait trois
défauts, tous mesurés par la revue du 6 septembre :**

1. **Verte quand elle n'a rien mesuré.** Aucune garde de code de retour ni de non-vacuité : si
   `g++` échoue (un en-tête absent en cours de tâche) ou si le glob ne correspond à rien, l'erreur
   part sur stderr et la sortie est **VIDE** — le verdict de succès. C'est le mode « vert sans
   mesure » contre lequel `couches.py:387` et `balayage.py:189` portent déjà une sortie 2.
2. **Rouge sur du code juste.** `web/dom/document.hpp:13` inclut `web/url/url.hpp` ; `web/bind`
   inclut `web/dom/host.hpp`, qui inclut `document.hpp` : la commande sortait
   `src/web/url/url.hpp` dès la première compilation. Le réflexe est d'élargir l'exclusion jusqu'à
   ce qu'elle passe — et une exclusion relâchée ne prouve plus rien.
3. ⚠️ **Aveugle aux `..`, c'est-à-dire à l'arête exacte que le jalon interdit.** `g++ -MM` rend
   littéralement `src/web/js/../dom/host.hpp` ; la chaîne **contient** `src/web/js/`, donc
   `grep -v 'src/web/js/'` l'**avale**, alors que l'inclusion résout sur `src/web/dom/host.hpp`.

**Retenu : un outil, `tools/hermeticite.py`, livré par la tâche 1 avec son épreuve.** Il fait ce
que la ligne de shell ne pouvait pas faire :

- il lance `g++ -std=c++20 -I src -MM` sur chaque `.cpp` du module et **sort 2** sur tout code
  de retour non nul, sur un module sans `.cpp`, ou sur une liste de dépendances vide ;
- il **normalise chaque chemin** (`os.path.normpath`) **avant** de le comparer — c'est ce qui
  ferme le trou n° 3 ;
- il compare contre une **liste d'inclusion ancrée**, jamais une exclusion :

| Module | Ce que sa clôture transitive a le droit de contenir sous `src/web/` |
|---|---|
| `web/js` | `src/web/js/**`, `src/web/engine/interrupt.hpp` — **rien d'autre** |
| `web/bind` | `src/web/js/**`, `src/web/bind/**`, `src/web/dom/**`, `src/web/engine/interrupt.hpp`, et **`src/web/url/url.hpp`, avec sa raison** : il arrive par `document.hpp`, que `host.hpp` inclut ; `web/url` est une feuille de type-valeur. ⚠️ `web/bind` **n'a pas** le droit de l'inclure **directement** : `couches.py` (direct) et `-MM` (transitif) ne mesurent pas la même chose, et c'est la division du travail, pas une contradiction à réparer en élargissant la règle |

- et son `--essai` est **rouge-puis-vert** : il écrit dans `/var/tmp` un arbre-témoin de trois
  fichiers (un `#include "web/js/../dom/host.hpp"` sous `src/web/js/`, une inclusion légitime,
  et un module **vide**), et vérifie que l'arête ressort, que le module vide sort 2, et que la
  légitime passe. **La tâche 1 consigne que l'épreuve échoue AVANT la normalisation**, sinon elle
  ne prouve pas qu'elle mord.

Complément au lieur, **insuffisant seul** (un `dom::NodeId` rangé dans un `Obj` est tout-inline et
ne produit aucun symbole indéfini) mais utile :

```
nm -uC build-release/CMakeFiles/sshos_core.dir/src/web/js/*.o | grep sshos::web::dom    # -> vide
```

⚠️ **Ce que NI `-MM` NI `couches.py` ne voient : une déclaration anticipée inter-modules.** Ni
l'un ni l'autre ne lit autre chose que des `#include`. Et ce document s'y appuie **délibérément**
(`namespace bind { class WindowHeap; }` dans `js_runtime.hpp`, §4.3) — donc « aucune déclaration
anticipée entre modules » n'est pas une règle applicable. C'est le **quatrième trou** du §18.3, et
il a sa commande de recensement, à sortie nommée ligne par ligne.

---

## 5. La surface du langage — ce que « ES5.1 complet » veut dire ici

Aucun document amont ne l'écrit. Sans cette section, « ES5.1 complet » est une bonne intention et
chaque tâche tranchera pour elle-même.

### 5.1 La grammaire retenue

| Famille | Contenu |
|---|---|
| Littéraux | nombre (décimal, hexadécimal, exponentiel), chaîne (`'` et `"`, échappements `\n \t \\ \' \" \0 \xHH \uHHHH`), `true`, `false`, `null`, tableau, objet (y compris **accesseurs `get`/`set` dans un littéral**), `/motif/drapeaux` |
| Expressions | tous les opérateurs d'ES5.1, avec leur précédence et leur associativité : `. [] () new` · `++ -- delete void typeof + - ~ !` · `* / %` · `+ -` · `<< >> >>>` · `< > <= >= instanceof in` · `== != === !==` · `& ^ \|` · `&& \|\|` · `?:` · `= op=` · `,` |
| Instructions | `var`, bloc, `if`/`else`, `do`/`while`, `while`, `for`, `for…in`, `continue`, `break`, `return`, `with`, `switch`, étiquettes, `throw`, `try`/`catch`/`finally`, `debugger` (analysé, sans effet) |
| Fonctions | déclarations **remontées**, expressions, expressions nommées, `arguments`, `this`, fermetures, `Function.prototype.{call,apply,bind}` |
| ASI | insertion automatique de point-virgule, **complète** — y compris les trois règles de restriction (`return`/`break`/`continue`/`throw` suivis d'un saut de ligne, et `++`/`--` en tête de ligne) |
| Objets | chaîne de prototypes, `Object.{create,keys,getOwnPropertyNames,getPrototypeOf,defineProperty,defineProperties,getOwnPropertyDescriptor,freeze,seal,isFrozen,isSealed,preventExtensions,isExtensible}` ; attributs `writable`/`enumerable`/`configurable` ; accesseurs |
| Erreurs | `Error`, `TypeError`, `RangeError`, `SyntaxError`, `ReferenceError`, `EvalError`, `URIError`, avec `message`, `name` et chaîne de prototypes |

**Les quatre commodités de la décision 1** : `let` et `const` (**portée de bloc réelle**, et
`const` refusant la réaffectation), fonctions fléchées (`this` **lexical**, pas d'`arguments`
propre), gabarits de chaîne (`` `a${b}c` ``, **sans** gabarits étiquetés).

### 5.2 Ce qui est refusé, et refusé NOMMÉMENT

C'est la doctrine du dépôt, écrite au J2 : **un manque se déclare, il ne se tait pas.** Mais elle
ne s'applique pas de la même façon à une **syntaxe** et à un **nom**, et la première rédaction les
mettait dans le même sac.

| Construction | Ce qui se passe |
|---|---|
| **Syntaxe** postérieure à ES5.1 : `class`, `function*`, `yield`, `async`, `await`, `import`, `export`, `...`, `for…of`, `{a, b} =`, `[a, b] =`, `=>` avec destructuration | **erreur d'analyse nommée**, portant le mot-clé et le jalon : « `class` n'existe pas au jalon 3 ». Le script entier ne s'exécute pas, et la page porte une **rangée visible** |
| **Globaux** postérieurs à ES5.1 : `Symbol`, `Proxy`, `Reflect`, `Map`, `Set`, `WeakMap`, `Promise` | ⚠️ **PAS une erreur d'analyse** : ce sont des **identifiants ordinaires**. Les refuser à l'analyse ferait de `var Map = {}` une erreur de syntaxe, et surtout ferait mourir le script entier sur `if (typeof Map === 'undefined') { … }` — l'idiome de détection de fonctionnalité — au lieu de prendre sa branche de repli. Ils sont **non déclarés** : `typeof` rend `"undefined"` comme ES5.1 l'exige, et un accès nu lève le `ReferenceError` ordinaire, **dont le message est enrichi** par la table du paragraphe suivant |
| **Méthode** postérieure à ES5.1 appelée sans polyfill (`[].find(f)`, `s.startsWith(x)`, `Object.assign(…)`) | la propriété **n'existe pas** — `'find' in Array.prototype` reste faux, donc un polyfill **s'installe**. L'appel lève le `TypeError` ordinaire, **dont le message nomme la méthode et le jalon** : « `Array.prototype.find` n'existe pas au jalon 3 » plutôt que « `undefined` n'est pas une fonction » |
| Une propriété d'expansion sur un enveloppeur de nœud | **`TypeError` nommé** (§13.3) |
| `<script src>` | `ScriptOutcome::Refused`, **rangée visible** |

⚠️ **Pourquoi pas une entrée-souche par nom absent**, comme la première rédaction le proposait :
une souche est une **propriété**. Elle rendrait `if (Array.prototype.find)` vrai, le polyfill ne
s'installerait pas, et la page casserait **précisément** sur les sites qui ont prévu le cas. Et
pour ES5.1 lui-même la table serait vide — c'est la décision 1. La forme retenue ne pose **aucune**
propriété : c'est une table `inline constexpr` de noms connus (`{"Array.prototype", "find"}`, …)
consultée **uniquement pour rédiger le message** quand un appel tombe sur `undefined` ou qu'un nom
global est introuvable. Elle ne change aucune sémantique, donc elle **n'est pas un écart** et le
compte du §20.1 reste à trois. Son seul rôle est que la rangée visible dise **quoi** manque.

### 5.3 Le mode strict — reconnu, non appliqué

`"use strict"` en tête de programme ou de corps de fonction est **reconnu comme directive**
(donc consommé, et non évalué comme une expression) et **sa sémantique n'est pas appliquée** :
`this` reste l'objet global dans un appel libre, une affectation à une variable non déclarée crée
toujours une globale, `delete` sur une variable rend `false` au lieu de lever, les doublons de
paramètres sont acceptés.

**C'est un écart silencieux, et c'est pour ça qu'il est écrit ici et répété au §20.** L'alternative
— refuser `"use strict"` — a été écartée parce que la directive ouvre une part énorme du code
réel, qui serait alors intégralement rejetée.

### 5.4 Les portées : une chaîne de maillons réifiés, et ce que ça achète

**Décision : aucune analyse de portée à la compilation. Un environnement est un `Obj`, et la
résolution d'un nom remonte une chaîne de maillons par nom interné.**

⚠️ **Mais un maillon n'est PAS « un `Obj` » tout court, et la première rédaction le laissait
croire.** ES5.1 a deux sortes d'enregistrements d'environnement — déclaratif et objet — et leurs
différences sont **observables**. Un maillon unique ne peut pas les rendre toutes les deux : la
revue en a rejoué trois divergences silencieuses. **Chaque maillon porte donc un drapeau de
nature, posé au site d'empilement** (`PushScope`, `PushWith`, l'objet global) **et lu au site de
recherche** :

| Nature | Prototype de son `Obj` | Recherche d'un nom | `delete` d'un nom | Appel d'une fonction trouvée là |
|---|---|---|---|---|
| **Déclaratif** (fonction, bloc `let`/`const`, `catch`, nom d'une expression de fonction) | **nul**, toujours | propriété **propre** seule | les liaisons de `var`, de fonction et les paramètres sont posées `configurable = false` : `delete x` rend `false` et la liaison **survit** | `this` = `undefined` → l'objet global (non strict) |
| **Objet de `with`** | celui de l'objet | `[[HasProperty]]` **avec la chaîne de prototypes** | supprime la propriété et rend `true` | ⚠️ **`this` = l'objet du `with`** — c'est `with (document) { write("…") }`, dans le domaine même du jalon |
| **Global** | `Object.prototype` | `[[HasProperty]]` avec prototypes (`typeof hasOwnProperty === "function"` sans déclaration) | idem objet, et `var` au niveau global est `configurable = false` | `this` = l'objet global |

**Précision posée à l'écriture du plan (6 septembre)** : le maillon est une cellule **`Env`** à
trois champs — `nature`, `Obj* objet`, `Env* parent` — et non l'`Obj` lui-même. Pour un maillon
déclaratif, `objet` est un `Obj` **à prototype nul** créé pour lui ; pour un maillon `with`,
`objet` **est** l'objet de l'utilisateur, sur lequel on ne peut pas poser de drapeau de portée
puisqu'il circule ailleurs dans le script. Les liaisons vivent toujours dans un `Obj` : le
dessin ne change pas, il devient représentable. `CellKind` gagne `Env`.

⚠️ **Le piège classique de la réification par objets est la première ligne** : si un maillon
déclaratif héritait d'`Object.prototype`, `toString`, `valueOf`, `hasOwnProperty` et `constructor`
se résoudraient **au premier maillon** et masqueraient la variable externe du même nom — sans
exception, sans journal. D'où le prototype **nul**, imposé à la fabrique du maillon et non laissé
à la discipline.

**Quatre cas obligatoires**, un par ligne de divergence : `var x; delete x === false && typeof x`
vaut `"undefined"` ; un `var toString = 1` externe reste visible depuis une fonction imbriquée ;
`with (o) { f() }` appelle `f` avec `this === o` ; une propriété **héritée** de l'objet est visible
sous `with`.

Ce que ce dessin achète, et c'est la raison du choix :

- **`with` est simple** : empiler un maillon de nature « objet ». Sans environnements réifiés,
  `with` serait à refuser, alors qu'il est dans ES5.1.
- **`eval` direct est simple** : compiler avec la chaîne de portée de l'appelant. Un `eval` qui
  déclare une variable la déclare dans le maillon **variable** de l'appelant, comme la norme
  l'exige.
- **Les fermetures sont simples** : un `Fun` tient la tête de sa chaîne, le marqueur la trace
  comme n'importe quel `Obj`. Aucune analyse d'échappement, aucune « cellule » spéciale.
- **Le ramasse-miettes n'a rien de particulier à savoir** : un maillon est un objet.
- `let`/`const` : un maillon déclaratif de plus par bloc qui en déclare, et un drapeau
  d'immuabilité par entrée.

**Ce que ça coûte, dit d'avance** : chaque accès à une variable est une recherche par table,
répétée à chaque maillon de la chaîne. C'est **lent**. C'est aussi **remplaçable sans changer une
seule signature publique** — l'analyse de portée et les index de créneaux sont un travail de J4,
nommé au §21. *Correct, lent, remplaçable.*

⚠️ **La comparaison de clés est une comparaison de POINTEURS** parce que les noms littéraux sont
internés (§7.1) : « lent » veut dire « une table de hachage par maillon », pas « une comparaison
de chaînes ».

### 5.5 Les bornes de l'analyseur

| Borne | Valeur | Raison |
|---|---|---|
| `kMaxScriptBytes` | 1 Mio | la compilation **n'est pas reprenable** (§8), donc son coût est borné **à l'entrée**. Au-delà : refus nommé, jamais une compilation à moitié |
| `js::kMaxNestingDepth` | 256 | un analyseur par descente récursive meurt sur `((((…))))`. Le dépôt a **deux SIGSEGV par récursion**, et `collect_text()` a été mesurée tuant le processus à 100 000 niveaux en `-O2`. Même valeur et même esprit que `TreeBuilder::kMaxProfondeur = 256`. Franchie → **erreur d'analyse nommée** |

⚠️ **Les deux sont NON MESURÉES**, et aucune ne se cite comme un fait avant son relevé (§16).
**Le point de rupture réel de la récursion doit être mesuré**, pas supposé : sans cette garde, le
premier fuzz du J3 tue le processus et on croira que c'est la machine.

---

## 6. Les valeurs et le modèle d'objet — `web/js`

### 6.1 `Value` : structure taguée de 16 octets, **pas** de NaN-boxing

```cpp
// src/web/js/value.hpp -- FEUILLE : n'inclut que <cstdint>.
enum class CellKind : uint8_t { Str, Chunk, Env, Obj, Arr, Args, Fun, Regex, Box };

// AUCUNE VIRTUELLE SUR `Cell`, ET C'EST LA LEÇON MESURÉE DU J2 : une vtable
// vivante échappe à -Wunused ET à atteignabilite.py. Un `kind` + un switch
// exhaustif donne le garde du compilateur ; une vtable ne le donne pas.
class Cell {
 public:
  [[nodiscard]] CellKind cell_kind() const { return kind_; }
 protected:
  explicit Cell(CellKind k) : kind_(k) {}
 private:
  friend class Heap;
  CellKind kind_;
  bool     marked_ = false;
  uint32_t bytes_  = 0;        // ce que CETTE cellule impute au plafond
  Cell*    next_   = nullptr;  // liste intrusive de TOUT l'alloué
};

enum class Type : uint8_t { Undefined, Null, Bool, Number, String, Object, Function };

class Value {
 public:
  constexpr Value() = default;                       // undefined
  static constexpr Value undefined();
  static constexpr Value null();
  static constexpr Value boolean(bool b);
  static constexpr Value number(double d);
  static Value string(Str* s);      // JAMAIS nullptr : une Value::String sans
  static Value object(Obj* o);      // cellule serait indistinguable d'undefined
  static Value function(Fun* f);    // pour le marqueur

  [[nodiscard]] constexpr Type js_type() const;
  // PRÉCONDITIONS, PAS DE VÉRIFICATION : l'appelant vient de lire type().
  [[nodiscard]] bool   as_bool()   const;
  [[nodiscard]] double as_number() const;
  [[nodiscard]] Str*   as_str()    const;
  [[nodiscard]] Obj*   as_obj()    const;   // valable pour Arr, Fun, Regex, Box
  [[nodiscard]] Fun*   as_fun()    const;

  // LE SEUL POINT QUE LE MARQUEUR LIT. nullptr sur une valeur immédiate.
  [[nodiscard]] Cell* as_cell() const;

  // === ET == DE JS NE SONT PAS CEUX DE C++ : on n'offre pas le piège.
  bool operator==(const Value&) const = delete;
 private:
  Type t_ = Type::Undefined;
  union { bool b_; double d_; Cell* c_; };
};

[[nodiscard]] bool     strict_equals(const Value& a, const Value& b);   // ===
[[nodiscard]] bool     to_boolean(const Value& v);                      // ne peut pas lever
[[nodiscard]] int32_t  to_int32(double d);
[[nodiscard]] uint32_t to_uint32(double d);
// ⚠️ IL N'EXISTE PAS DE `to_number(const Value&)` NI DE `to_string(const Value&)`
// LIBRES. ToPrimitive peut appeler du JavaScript (valueOf/toString définis en
// JS) : une fonction libre qui pourrait le faire recréerait la récursion C++
// que la machine à pile existe pour supprimer. Ce sont des OPCODES (§9.4).
```

**Pourquoi PAS le NaN-boxing**, dans l'ordre de poids :

1. **Le garde du compilateur.** `common/overloaded.hpp` se décrit lui-même comme « le garde
   permanent du projet » et a fermé « la famille de défaut la plus coûteuse de ce projet, vingt-
   quatre fois ». Un mot de 64 bits bit-triché n'offre **aucune** exhaustivité : ajouter un genre
   de valeur au J4 ne casserait rien, ça produirait un silence.
2. **ASan/UBSan tournent sur les 1 854 cas Debug.** Le NaN-boxing vit d'allers-retours
   pointeur ↔ double ; écrit proprement ce n'est pas de l'UB, mais c'est du code qu'on ne défend
   pas en revue sans un banc.
3. **Le gain est de 8 octets par case** sur une pile bornée à `kMaxStack`, contre un `RLIMIT_AS`
   de 2 Gio. Le gain ne paie pas le garde perdu.

**L'échappatoire reste ouverte, et c'est ce qui rend le choix réversible** : la représentation ne
fuit **jamais** hors de `value.hpp` — aucun accès à l'`union` ailleurs. Le jour où un banc dit que
le boxage coûte, la réécriture touche `value.hpp` et le corps de `vm.cpp`, rien d'autre.

⚠️ **AUCUN `static_assert(sizeof(Value) == 16)`.** Figer un `sizeof` dans un contrat est le test
complaisant que la doctrine du dépôt interdit. C'est le banc qui l'imprime.

### 6.2 Le modèle d'objet — cinq formes, un seul `switch`

| Cellule | Ce qu'elle ajoute | Pourquoi elle n'est pas un `Obj` avec un drapeau |
|---|---|---|
| `Obj` | prototype, table de propriétés **ordonnée par insertion** (`for…in`), attributs `writable`/`enumerable`/`configurable`, accesseurs, `extensible`, et le couple étranger (`Foreign*`, `ForeignRef`) | — |
| `Arr : Obj` | un `std::vector<Value>` **dense** et la sémantique magique de `length` | un tableau JS de 100 000 éléments dans une table de hachage indexée par chaîne est le défaut de performance le plus banal d'un moteur naïf |
| `Fun : Obj` | `Chunk*` + point d'entrée + tête de chaîne de portée, **ou** un natif, **ou** une liaison (`bind`) | `typeof` doit rendre `"function"`, et `Value::Type::Function` en fait un test de type et non un test de champ |
| `Regex : Obj` | le programme compilé et les drapeaux (`lastIndex` reste une **propriété ordinaire**, comme ES5.1 l'exige) | §11 |
| `Box : Obj` | une valeur primitive (`Number`, `String`, `Boolean`, `Date`) et un nom de classe | `Object.prototype.toString` doit rendre `[object Date]`, et `new Number(3)` doit être un objet |

⚠️ **AUCUN DESTRUCTEUR VIRTUEL, DONC LE BALAYEUR DOIT FAIRE UN `switch` ET DÉTRUIRE LE TYPE
EXACT.** `delete static_cast<Obj*>(c)` sur un `Arr` serait de l'UB. Le `switch` est exhaustif sur
`CellKind`, donc `-Wswitch -Werror` refuse une forme neuve sans branche de destruction — c'est le
même garde qui a déjà mordu sur `TreeBuilder::Action`.

⚠️ **L'accès à une propriété sur une PRIMITIVE ne matérialise PAS d'enveloppe.** `"abc".length` et
`(3).toFixed(2)` sont traités par le répartiteur avec le prototype intégré correspondant et un
`this` primitif. Sans cette règle, chaque `s.length` d'une boucle allouerait un `Box` — et le
plafond du tas se remplirait de déchets invisibles.

### 6.3 Les tables, et le garde `_GLOBAL__sub_I_`

```cpp
enum class Op : uint8_t { /* ... */ kCount };
struct OpInfo { std::string_view nom; uint8_t operandes; int8_t delta_pile; };

// ⚠️ `inline constexpr`, JAMAIS un std::vector ni un unordered_map à portée de
// fichier : tout src/**/*.cpp entre dans sshos_core, donc DANS LE DÉMON, et un
// ctor global s'exécuterait au DÉMARRAGE DU BUREAU.
// ⚠️ UN TABLEAU C DONT LA TAILLE VIENT DE L'INITIALISATEUR, JAMAIS UN
// std::array<OpInfo, Op::kCount> : avec ce dernier, kOpInfo.size() VAUT kCount
// par définition du type, l'agrégat court est légal, les cases manquantes sont
// value-initialisées, et l'assertion ne peut JAMAIS échouer.
inline constexpr OpInfo kOpInfo[] = { /* une ligne par opcode, dans l'ordre */ };
static_assert(std::size(kOpInfo) == static_cast<size_t>(Op::kCount),
              "un opcode neuf sans sa ligne de table NE COMPILE PAS");
```

⚠️ **La première rédaction portait la forme `std::array<OpInfo, kCount>`, et son assertion était
TAUTOLOGIQUE** — mesuré sous les drapeaux exacts du projet : trois opcodes, deux lignes de table,
le `static_assert` **passe**. L'opcode surnuméraire recevait `nom == ""` et `operandes == 0` : le
décodeur avançait d'un cran **de trop peu** et lisait l'octet d'opérande comme l'opcode suivant.
Flux mal lu, sans plantage, produit **par le garde même** qui devait l'empêcher. La forme retenue
échoue réellement (`note: the comparison reduces to '(2 == 3)'`). **La même règle vaut pour
chaque table du jalon** — natifs, noms connus du §5.2, attributs du §12.

Vérification, **au rapport de tâche**, sur les **objets** et non sur l'archive (`ar` ne garde que
le nom de base, et l'archive contient déjà des homonymes ; un filtre par nom manglé attribuerait
au J3 un ctor de `common/net.cpp`, qui définit `bind_abstract`) :
`nm build-release/CMakeFiles/sshos_core.dir/src/web/{js,bind}/*.o | grep _GLOBAL__sub_I_` →
**vide**, avec une garde de non-vacuité sur la liste des `.o`.

### 6.4 ⚠️ `ToString` d'un nombre — la fonction qui produit du faux sans planter

ECMA-262 §9.8.1 exige la **plus courte** représentation décimale qui se relit à l'identique.
`printf("%.17g")` rend `0.30000000000000004` là où la norme veut `0.3` : un rendu **plausible et
faux**, exactement la classe de défaut que le mode lecture a payée au J2.

⚠️ **La première rédaction proposait « les précisions 1 à 17 avec `snprintf`, garder la première
qui se relit », et la disait « la plus courte par construction ». C'est FAUX**, et rejoué : `%.Pg`
rend le décimal à P chiffres le plus **proche**, or l'intervalle d'arrondi d'un double est
**asymétrique aux puissances de deux** — et la glibc arrondit au demi-pair. Résultat :
`5.9604644775390625e-8` (17 chiffres) pour 2⁻²⁴, là où `5.960464477539063e-8` (16) se relit
aussi. **46 des 2 098 puissances de deux exactes** ; aucune autre valeur sur un million de tirages.
Les deux se relisent, les deux sont plausibles, un seul est conforme.

**Forme retenue** : à chaque précision p, tester **trois** candidats à p chiffres — le mantisse
arrondi et ses voisins ±1 sur le dernier chiffre ; garder le premier p pour lequel l'un d'eux se
relit, et parmi les valides du même p, celui que §9.8.1 désigne (le plus proche). Puis reformater :
**exponentiel si n > 21 ou n ≤ −6**, où 10ⁿ⁻¹ ≤ |x| < 10ⁿ — donc `1e21` s'écrit `1e+21` et `1e20`
s'écrit en entier — et l'exposant **sans zéro de remplissage** (`1e-7`, jamais le `1e-07` de `%g`).

⚠️ **Forme LIVRÉE, depuis la revue finale de la phase A (16 octobre 2026)** : la recherche par
précisions coûtait **~13 µs par appel** (jusqu'à 17 × 3 `snprintf`/`strtod`) — `'' + i` sur
100 000 tours : 1,3 à 1,5 s. Elle est remplacée par **deux chemins** : un entier de valeur absolue
< 2⁵³ s'écrit en décimal **exact** (au plus 16 chiffres, donc jamais d'exposant), et le reste par
`std::to_chars` au format scientifique **sans précision** — la plus courte représentation qui se
relit et, parmi les plus courtes, la plus proche (C++17 [charconv.to.chars]), soit exactement ce
que §9.8.1 désigne. Le reformatage ci-dessus (seuils d'exposant, `-0` → `"0"`, `NaN`, `Infinity`)
est inchangé. **Équivalence vérifiée** contre le `repr` de Python (même définition) reformaté en
JS : les 2 098 puissances de deux, 300 000 tirages de 64 bits finis et 40 000 entiers et
demi-entiers — **0 différence**, et 0 avec l'ancienne forme. `'' + i` sur 100 000 tours :
0,2 à 0,3 s.

**Cas obligatoires** : `0.1+0.2`, `1e20`, `1e21`, `1e-6`, `1e-7`, `-0`, `NaN`, `Infinity`,
`5e-324`, `2^53`, **`Math.pow(2,-24)` et `Math.pow(2,-44)`**. ⚠️ **L'aller-retour fuzzé ne suffit
pas** : il ne teste que la **relecture**, jamais la **longueur**, donc il est aveugle au défaut
ci-dessus. Il compare la longueur contre une recherche exhaustive, et parcourt **toutes** les
puissances de deux, pas seulement des tirages.

---

## 7. Les chaînes — UTF-16, un seul bloc, internement à deux étages

```cpp
class Str final : public Cell {
 public:
  [[nodiscard]] size_t length() const;            // UNITÉS UTF-16
  [[nodiscard]] const char16_t* units() const;     // juste après l'en-tête
  [[nodiscard]] char16_t unit_at(size_t i) const;      // précondition i < len_
  [[nodiscard]] uint32_t hash() const;
  [[nodiscard]] bool interned() const;
  static constexpr size_t kMaxLength = 8u * 1024u * 1024u;   // 16 Mio d'octets
 private:
  friend class Heap;
  uint32_t len_ = 0, hash_ = 0;
  bool interned_ = false;
  // `chars_` N'EXISTE PAS : les unités suivent l'en-tête dans la MÊME
  // allocation. Un second pointeur voudrait dire une seconde libération au
  // balayage, et une occasion de plus de se tromper.
};
```

`'é'.length === 1` et une paire de substitution vaut 2 : **vrai par construction**. La décision 4
est tenue mécaniquement, pas par discipline.

### 7.1 Deux étages d'internement, et la raison de chacun

```cpp
[[nodiscard]] Str* Heap::intern(std::u16string_view s);      // NOMS de propriétés
[[nodiscard]] Str* Heap::new_string(std::u16string_view s);  // CONTENU
```

- **Les noms LITTÉRAUX sont internés** — ceux qui viennent du bytecode (`o.foo`, `var x`). La
  comparaison de clés devient une comparaison de **pointeurs** ; c'est le chemin chaud (le pont
  compare chaque accès contre `nodeName`, `firstChild`, `appendChild`, `write`…). Ils sont bornés
  par la taille de la source, elle-même bornée par `kMaxScriptBytes`.
- **Les clés CALCULÉES ne le sont JAMAIS** (`o[s]`) : recherche par `std::u16string_view`. Sans
  cette séparation, `for (var i=0;i<1e6;i++) o[String(i)]=1;` fait grossir une table dans un tas
  plafonné — **la pire fuite possible**. Cas :
  `web_js_a_million_computed_keys_never_grow_the_name_table`.
- **La table d'internement est FAIBLE**, purgée au balayage comme la table d'enveloppeurs.
- Le **contenu** (`s += "x"` en boucle) n'est jamais interné : cellules ordinaires, ramassées.

**Les substituts ISOLÉS sont des valeurs LÉGALES dans la VM** (`'\uD800'` est une chaîne d'une
unité, et ES5.1 l'exige) ; c'est **à la frontière du pont** qu'ils deviennent U+FFFD (§13.5).

⚠️ **La concaténation est O(n) et `s = s + s` en boucle atteint des Mio en vingt tours.**
`Str::kMaxLength` dépassée → `RangeError`. **NON MESURÉE.**

---

## 8. Le compilateur

**Trois passes séparées, trois fichiers, trois campagnes de tests** : `Lexer` → `AstParser` →
`Compiler`. L'arbre est un intermédiaire **jetable**, détruit à la fin de `compile()` ; il ne vit
pas dans le tas JS et n'est jamais visible d'un script.

```cpp
// src/web/js/compiler.hpp
struct CompileError { std::u16string message; uint32_t line = 0, col = 0; };
[[nodiscard]] Chunk* Compiler::compile(Heap& h, std::u16string_view source,
                                       Interrupt& in, CompileError& err);
```

- **Rend `nullptr`** sur erreur de syntaxe, sur dépassement de `kMaxNestingDepth`, sur
  dépassement de `kMaxScriptBytes`, ou sur interruption — et `err` est **toujours** renseignée,
  avec ligne et colonne, parce que le message devient une **rangée visible**.
- ⚠️ **`Lexer::jeton_suivant()` et `AstParser` consultent `Interrupt`** — un jeton, un nœud. Sans ça, un
  script minifié de 1 Mio est **un seul appel sans une seule consultation** et le moteur cesse de
  répondre pendant toute la compilation. C'est exactement le défaut que `kFeedSlice` existe pour
  fermer côté HTML, réintroduit par la porte neuve.
- ⚠️ **La compilation n'est PAS reprenable** : elle consulte et **abandonne**. Sous rafale
  continue de `Stop`, elle recompile sans converger. C'est le **résidu déjà déclaré du J2** (« un
  `Stop` par tour reste un pied de nez que rien ne borne »), pas un résidu neuf — et il ne doit
  pas être présenté comme tel.
- **L'analyseur descendant est récursif**, borné par `kMaxNestingDepth` = 256 ; la **machine**, en
  revanche, n'a aucune récursion (décision 2). Les deux affirmations coexistent et il faut les
  distinguer : la borne de l'analyseur est une **garde**, celle de la machine est une **propriété
  structurelle**.

### 8.1 Le bytecode

Pile d'opérandes explicite, opcodes d'un octet, opérandes en petit-boutien. Familles :
constantes · variables (`GetName`/`SetName`/`DeclVar`/`DeclLet`, par nom interné, à travers la
chaîne de portée) · propriétés (`GetProp`/`SetProp`/`GetElem`/`SetElem`/`DeleteProp`) ·
arithmétique et comparaison · sauts (`Jump`, `JumpIfFalse`, `JumpIfTrue`, `JumpIfUndefined`) ·
appels (`Call`, `CallMethod`, `New`, `Return`) · objets et tableaux (`NewObject`, `NewArray`,
`DefineAccessor`) · exceptions (`Throw`, `PushHandler`, `PopHandler`, `Finally`) · portées
(`PushScope`, `PopScope`, `PushWith`) · itération (`ForInInit`, `ForInNext`) · coercition
(`ToPrimitive`, `ToNumberOp`, `ToStringOp`, `ToObjectOp`).

`Chunk` est une **cellule** (donc ramassée) qui porte : le code, la table de constantes (`Value`,
donc tracée par le marqueur), la table des lignes pour les messages d'erreur, et les programmes
`Regex` compilés des littéraux `/…/` (§11.6).

⚠️ **Le `switch` de répartition est exhaustif sur `Op`** : `-Wswitch -Werror` refuse un opcode
neuf sans consommateur. C'est le même garde qui a obligé `HtmlParser::pump()` à écrire sa branche
manquante au J2. **Mais il ne garantit ni que l'opcode soit ÉMIS, ni qu'il soit EXÉCUTÉ** — c'est
l'oracle **O6** qui ferme ça (§24.3).

---

## 9. La machine à pile

```cpp
enum class Step : uint8_t { Next, Pushed, Returned, Threw, Interrupted, Aborted };

// CE QU'UN NATIF REND, ET CE QU'eval() REND. ⚠️ UN NATIF NE REND JAMAIS UN
// `Step` : `Step` est le vocabulaire de la BOUCLE, `Completion` celui d'un
// appel. C'est le répartiteur qui traduit -- une seule fois, dans un switch
// exhaustif -- et cette séparation est ce qui empêche un natif de prétendre
// pousser une trame (§9.5).
struct Completion {
  enum class Kind : uint8_t { Normal, Throw, Interrupted, Abort };
  Kind  kind = Kind::Normal;
  Value value;                 // la valeur, ou l'exception si kind == Throw
};

class Vm {
 public:
  explicit Vm(Heap& h, Obj* global);
  [[nodiscard]] Completion eval(std::u16string_view source, Interrupt& in);   // tests
  [[nodiscard]] Step       dispatch(Interrupt& in);
  [[nodiscard]] bool       in_flight() const;
  void                     abandon();
  void                     trace_roots(Tracer& t);
  [[nodiscard]] size_t     runs_refused_for_tests() const;
  [[nodiscard]] size_t     safepoints_for_tests() const;
 private:
  void push_frame(...);          // PRIVÉE : grep -rn "push_frame" src/ -> vm.cpp seul
  std::unique_ptr<Value[]> pile_;   // ⚠️ TAILLE FIXE, JAMAIS UN std::vector
  uint32_t sp_ = 0;
  std::vector<Frame> trames_;
};
```

### 9.1 ⚠️ La pile d'opérandes est un `unique_ptr<Value[]>` de taille fixe, jamais un `vector`

Les natifs reçoivent `const Value* argv` **pointant dans la pile**. Un `push_back` qui réalloue
ferait **pendre chaque `argv`** que la trame C++ en cours tient. Avec un tableau de taille fixe
`kMaxStack` alloué au constructeur plus un index, il n'y a **aucun `push_back` où se tromper**.
Coût : un bloc par document, sous `RLIMIT_AS` = 2 Gio. Débordement → `RangeError` (« pile
d'exécution épuisée »), jamais un SIGSEGV.

### 9.2 Le point de sûreté — un seul, en tête de boucle

```cpp
for (;;) {
  in.poll();                                   // §15 : à CHAQUE instruction
  if (heap_.pressure()) heap_.collect_garbage();   // AVANT le test d'arrêt : un
  if (in.stopped()) {                          // script coupé laisse un tas propre
    suspended_ = true;
    return Step::Interrupted;
  }
  if (++steps_ > kMaxSteps) return Step::Aborted;
  const uint32_t pc_instr = pc_;               // ⚠️ LE POINT DE REPRISE (ci-dessous)
  const Op op = static_cast<Op>(code_[pc_++]);
  const Step st = executer(op);                // switch exhaustif, -Wswitch -Werror
  if (st == Step::Pushed || st == Step::Interrupted || st == Step::Retry) pc_ = pc_instr;
  ...
}
```

(`Step::Retry` : le rejeu sur refus du tas, plus bas — l'étape de la trame n'est **pas** remise à
zéro.)

⚠️ **« La boucle réexécute la même instruction » ne se fait pas tout seul, et la première
rédaction ne disait pas comment.** Quand un gestionnaire rend `Pushed` ou `Interrupted`, `pc_` a
déjà dépassé l'opcode **et ses opérandes** ; sans rembobinage, la passe suivante lirait un octet
d'opérande comme un opcode, et le `switch` exhaustif exécuterait une instruction arbitraire — en
silence, en Release. D'où **deux règles**, qui vont ensemble :

1. **`pc_instr` est relevé avant la lecture de l'opcode et restauré sur `Pushed`/`Interrupted`/`Retry`.**
   Pour une trame **appelante** suspendue sous un appelé, c'est ce `pc_instr` qui est rangé dans
   la trame (`Frame::pc_reprise`, tracée au §10.2 comme le reste de la trame).
2. **Un gestionnaire qui peut rendre `Pushed` ou `Interrupted` ne touche ni `sp_` ni le contenu
   de `[0, sp_)` avant de s'être engagé**, à une exception près, et elle est la clé de la
   coercition : une valeur **déjà coercée remplace son argument EN PLACE, dans sa case de pile**.
   Elle est donc **enracinée par la pile**, qui est tracée — c'est ce qui rend sûr le fait qu'une
   collecte survienne pendant que l'appelé de coercition suivant tourne. Le curseur de la trame
   dit combien de cases sont déjà converties ; réexécuter l'instruction les **saute**.

Cas : `web_js_an_interrupted_instruction_replays_from_its_first_byte`, qui interrompt en plein
`CallMethod` à opérande multi-octets, **en mode torture**, et vérifie que les effets de bord de la
coercition ne sont ni perdus ni rejoués.

Conséquences, toutes charge-portantes :

- **La fenêtre entre « un natif est sur la pile C++ » et « une collecte peut démarrer » est de
  ZÉRO instruction.** `Heap::new_*()` **ne collecte jamais** : il alloue, compte, et pose
  `pressure_`. Vérifiable : `collect_garbage()` est **privée**, un seul appelant,
  `grep -rn "\.collect_garbage()" src/web/` rend **une** ligne.
- **Aucun `HandleScope`, aucun `Rooted<T>`** pour l'enracinement **transitoire**. Un natif peut
  tenir un `js::Obj*` dans un local C++ à travers plusieurs allocations. Cette simplification
  supprime **en bloc** la famille de bogues la plus fournie de tout moteur JS.
- **`compile()` peut rendre un `Chunk*` nu** à un local C++ avant que quoi que ce soit ne
  l'enracine, parce qu'**aucune collecte ne tombe entre ce retour et l'enracinement** — et non
  parce qu'« aucune `Vm` ne tourne » : c'est faux pour un eval direct, que `Vm::entrer_eval()`
  compile **au milieu d'une instruction**, sous `dispatch()`. Légal **à cause de** la règle :
  aucune collecte dans une instruction, et `Vm::eval()` ne collecte qu'**avant** d'appeler
  `compile()` (§10.4 bis).
- **Le dépassement du SEUIL COURANT est borné par UNE instruction** — en général une cellule ou
  une chaîne d'au plus `Str::kMaxLength` (16 Mio) ; pour les deux exceptions nommées plus bas
  (`remove_index` et `despecialiser`, le reliquat de `ForInPrepare`), par le **plafond seul**. Jamais au-delà de
  `kHardBytes` : au plafond, la fabrique rend `nullptr` (aux surplus de capacité près que
  `charge_forced` compte d'office). ⚠️ **Le seuil courant n'est PAS `kSoftBytes`** (revue finale de
  la phase A, C1) : un seuil fixe restait franchi pour toujours dès que les **vivants** le
  dépassaient, et la machine collectait alors à **chaque** instruction — 120 010 collectes
  mesurées pour une boucle de 10 000 tours. Après chaque collecte, le seuil est **réarmé** d'après
  L, les octets vivants laissés : `seuil = max(kSoftBytes, min(2 L, L + (kHardBytes − L) / 2))` —
  la croissance géométrique (coût de collecte constant par octet alloué ; une boucle qui n'alloue
  pas ne collecte plus), plafonnée à mi-chemin de la marge restante pour qu'une collecte passe
  **avant** que les fabriques ne refusent. Le plancher `kSoftBytes` ne rend le seuil fixe d'origine
  que pour **L ≤ kSoftBytes / 2** (alors 2 L ≤ kSoftBytes) ; entre kSoftBytes / 2 et kSoftBytes,
  le seuil peut le dépasser (L = 20 Mio : 40 Mio) — la collecte vient plus tard, jamais plus tôt.
  Cas : `web_js_gc_the_threshold_rearms_above_the_live_set_after_a_collection`,
  `web_js_vm_a_live_set_above_the_soft_threshold_does_not_collect_every_instruction`.
- ⚠️ **Le seuil seul ne suffit pas — COLLECTER ET REJOUER SUR REFUS** (revue finale, N1). L est
  mesuré quand les **temporaires de pile vivent encore** ; le seuil peut donc s'asseoir près du
  plafond, et l'instruction suivante qui alloue gros atteint le plafond **avant** qu'un point de
  sûreté ne collecte, alors que le tas est plein de déchets. **Mesuré** : 46 Mio vivants, puis
  `n += (x + k).length` avec un temporaire de 10 Mio par tour, plafond 64 Mio — le code d'avant le
  réarmement finissait en 2,5–3,1 s, le seuil réarmé seul avortait (`Abort(Heap)`) ; deux autres
  politiques de seuil essayées par la revue avortaient aussi. **La règle** : une instruction dont
  une allocation est refusée **avant tout effet visible** — ni objet écrit, ni liaison, ni trame
  poussée ou dépilée, ni gestionnaire, ni pile sous ses opérandes — rend `Step::Retry`
  (`Vm::refus_du_tas()`). La boucle rembobine son pc **sans remettre son étape à zéro** ; le refus
  a posé la pression (`Heap::refus_`), le point de sûreté collecte, l'instruction se réexécute.
  **Une fois** : `Vm::rejeu_` dit qu'une collecte a déjà été faite pour elle, et un second refus
  est un vrai `Abort(Heap)` ; un refus **sans** pression (une chaîne au-delà de `kMaxLength`, que
  `new_string` refuse sans toucher au tas) avorte tout de suite, rejouer n'y changerait rien.
  `rejeu_` **survit** à un arrêt (la collecte précède le test d'arrêt) : `resume()` réexécute
  après elle. Le même scénario finit désormais en ~2,0–2,4 s (mesures de 2,0 à 2,38 s : le chiffre dépend de la charge de la machine). En Debug, `dispatch()` vérifie
  qu'un `Retry` n'a changé ni la profondeur des trames, ni les gestionnaires, ni `sp_`.
  **Les états partiels SÛRS à rejouer** : (a) une conversion déjà faite, écrite **en place** dans
  la case de son opérande — la réexécution la saute (`to_primitive` teste « primitive ? » avant
  toute étape) ; (b) l'étape d'un appel interne, que `appel_interne()` remet à sa valeur d'entrée
  sur tout échec sans trame ; (c) `recu` **consommé** par `to_primitive` (la méthode rendue par
  l'accesseur, l'objet rendu par une méthode) : il est **rendu** à la trame sur `Retry`, sinon
  l'étape 1/3 prendrait `undefined` pour la méthode et l'étape 2/4 pour la valeur — une
  conversion perdue en silence ; (d) la base de `GetNameCall` poussée avant l'appel du getter,
  retirée sur tout échec sans trame ; (e) les capacités de vecteurs grossies (chargées) par une
  réserve qui échoue ensuite — rien de visible. **Réordonnés pour pouvoir rejouer** :
  `ForInNext` n'avance son curseur **qu'après** la clé fabriquée (avant, le rejeu sautait
  l'indice) ; `Vm::remonter()` crée **toutes** les fermetures puis réserve la place des liaisons
  (`Obj::reserve_own`, géométrique) **avant** sa première liaison. **Hors exécution** :
  `Vm::eval()` recompile **une fois** après `collect_when_idle()` (par `Vm::collecter_au_repos()`) si la compilation est refusée
  sous pression, et rejoue de même `verifier_couche_lexicale` + `remonter` refusés avant toute
  liaison (`c` est enraciné par `programme_`) ; `entrer_eval` (un eval direct ou indirect, compilé
  au milieu de `CallEval`/`Call`) rejoue par le point de sûreté — la compilation, la vérification
  lexicale et le maillon neuf précèdent tout effet. **EXCEPTIONS NOMMÉES — Abort(Heap) direct, sans
  rejeu** (les sites sont, dans `vm.cpp` : les trois `add_own` refusés de `remonter()` — les deux
  boucles de fonctions et la boucle des `vars` —, `lever_apres_effet()`, la forme inconnue
  d'`appeler()`, et, **sans** passer par `tas_epuise()`, le `Completion{Abort, Heap}` de la
  `SyntaxError` de `Vm::eval()` ; `grep -n "tas_epuise()" src/web/js/vm.cpp` renvoie en plus la
  définition et l'appel de `refus_du_tas()` — refus **sans pression** ou second refus —, qui ne
  sont pas des exceptions nommées mais la règle) : dans `remonter()`, **après** sa première
  liaison (la boucle des `vars` comprise : la place est déjà réservée), (i) un `add_own` refusé —
  il ne peut plus l'être faute de tas, seulement sur `kMaxOwnProperties` ou un objet non
  extensible (inatteignable en phase A) — et (ii) la `TypeError` de l'étape 5.e dont l'objet d'erreur ne
  s'alloue pas : des liaisons déjà écrites seraient rejouées ; (iii) la forme de fonction
  inconnue d'`appeler()` (inatteignable, `assert`) ; (iv) hors exécution, dans `Vm::eval()`, la
  `SyntaxError` d'un script mal formé dont l'objet d'erreur ne s'alloue pas (aucune instruction ne
  tourne : rien à rejouer par le point de sûreté). Cas :
  `web_js_vm_big_temporaries_over_a_large_live_set_collect_on_refusal_and_complete` (le scénario
  mesuré, à l'échelle 1/16), `web_js_vm_a_live_set_that_truly_exceeds_the_ceiling_still_aborts_on_the_heap`,
  `web_js_vm_a_refused_allocation_replays_no_side_effect_wherever_it_lands` (le mur balayé sur
  chaque allocation d'un corps qui compte ses effets), `web_js_vm_a_retry_and_an_interruption_neither_lose_nor_replay_an_effect`,
  `web_js_vm_a_true_ceiling_aborts_even_when_every_retry_is_interrupted`,
  `web_js_vm_eval_collects_and_recompiles_once_when_compilation_is_refused`.
- **Trois instructions restent proportionnelles à une donnée, sans point de sûreté interne —
  EXCEPTIONS NOMMÉES**, déclarées aussi au §15.2 : `delete a[i]` sur la partie dense
  (`Arr::remove_index` : O(longueur de la queue) — la queue est re-clée en propriétés),
  `Object.freeze`/`Object.seal` d'un tableau (`Arr::despecialiser`, tâche 11c de la phase B :
  O(partie dense) — toute la partie dense est re-clée, sur le patron de `remove_index` ; puis
  les drapeaux, O(propriétés propres), sans allocation), et le
  reliquat de `ForInPrepare` (les propriétés **propres** de chaque maillon de la chaîne, plus la
  partie dense d'un tableau qui sert de **prototype**). La partie dense de l'objet parcouru, elle,
  est **paresseuse** depuis la revue finale (I4) : `ForInNext` fabrique un indice par instruction,
  et une clé sautée réexécute `ForInNext`, donc le point de sûreté passe entre deux sauts. Toutes
  trois allouent **avant** leur premier effet (`remove_index` et `despecialiser` font leurs clés et
  leurs réserves avant la première copie ; `ForInPrepare` n'écrit la pile qu'à la fin) : elles
  **rejouent** sur refus.
- Propriété observable, et son cas : `collections_for_tests()` ne change **jamais** entre l'entrée
  et la sortie d'un appel `Foreign`. Cas : `web_js_no_collection_happens_inside_a_foreign_call`.

⚠️ **Ce que le point unique NE supprime PAS** : l'enracinement **persistant**. Tout pointeur de
cellule tenu par un **membre C++** à travers plusieurs instructions doit être tracé. §10.2.

### 9.3 `kMaxSteps` — un budget par script

Sans lui, `<script>while(1){}</script>` fait tourner la boucle de `RendererCore` **pour toujours** :
chaque tour rend `Halt::Stopped`, remet `needs_layout`, repart. Le moteur reste répondant (il lit
son socket à chaque tour) et **brûle 100 % d'un cœur indéfiniment**. `RLIMIT_AS` ne borne pas le
CPU, et « jamais de tuerie automatique » parle du **processus**, pas d'un script.

```cpp
static constexpr size_t kMaxSteps = 200u * 1000u * 1000u;   // par SCRIPT, pas par page
```

Dépassement → `ScriptOutcome::Aborted` → rangée « ⟨script interrompu : budget d'exécution
épuisé⟩ », **et l'analyse reprend**. ⚠️ **NON MESURÉE** (§16). ⚠️ **Par script, et le nombre de
scripts d'une page n'est pas borné** : ce n'est donc pas un budget de page, et le résidu « rafale
de `Stop` » du J2 reste ouvert, non aggravé.

### 9.4 ⚠️ Un gestionnaire d'opcode qui doit appeler du JavaScript NE RÉCURSE PAS

C'est la règle qui tient toute la décision 2, et elle vaut **au-delà** de la coercition :

> Tout opcode dont la sémantique ES5.1 peut exécuter du code utilisateur **pousse une trame et
> rend `Step::Pushed`**. La boucle réexécute **la même instruction** au retour de l'appelé, et un
> **curseur** dans la trame dit ce qui est déjà fait.

La liste est close, et chaque entrée a une raison mesurable. ⚠️ **La première rédaction la
déclarait close avec trois trous** (revue du 6 septembre) : l'opérande gauche de `in`, l'appel
d'un natif C++, et les quatre intégrées qui **exécutent** du code (`eval`, `Function`, `call`,
`apply`). Les voici, à leur place :

| Opcode | Ce qui peut appeler du JS |
|---|---|
| `GetProp` / `GetElem` | un **accesseur** `get` ; et pour `GetElem`, la conversion de la **clé calculée** (`o[k]` avec `k` objet) |
| `SetProp` / `SetElem` | un accesseur `set` ; la clé calculée |
| `In` | ⚠️ ES5.1 coerce l'opérande **gauche** : `({toString: f}) in o` exécute `f`. Sans ça la clé devient `"[object Object]"` et `in` rend `false` en silence |
| `ToPrimitive` (donc `+`, `==`, `<`, `ToStringOp`, `ToNumberOp`) | `valueOf` / `toString` définis en JS. ⚠️ **L'ordre de coercition suit TOUJOURS la source** : `a > b` est `b < a` avec `LeftFirst = false`, et l'implémentation évidente (« échanger les opérandes ») coercerait dans l'ordre inverse — un effet de bord dans le mauvais ordre, sans exception |
| `Call` / `CallMethod` **vers un natif C++** | la coercition de ses **arguments** et de son **receveur** (§9.5) : `String.prototype.indexOf.call({toString: f}, "b")` fait `ToString(this)` **avant** d'entrer dans le natif, et `.call`/`.apply` rendent le receveur dynamique — **aucun `ToStringOp` émis à la compilation ne peut la couvrir** |
| `Call` / `CallMethod` **vers une méthode du pont** | la coercition des arguments, selon la spécification que **le pont** rend (`Foreign::arg_spec`, §13.1) — une méthode du pont n'est **pas** un `NativeEntry` |
| `Call` vers **`eval`, `Function`, `Function.prototype.call`, `.apply`** | elles **exécutent** du code. Ce ne sont **ni** des natifs C++ **ni** des intégrées auto-hébergées (`apply` sans `...` exige `apply` ; `eval` exige le compilateur) : le **répartiteur les reconnaît** et pousse lui-même la trame. `apply` lit `length` et les index de son tableau, qui peuvent être des accesseurs : même mécanisme de curseur |
| `New` | le constructeur |
| `ForInNext` | rien au J3, mais l'entrée existe pour que le J4 ne la rouvre pas |

**N'y figurent PAS, et pourquoi** : `DeleteProp` — `[[Delete]]` n'appelle jamais de code
utilisateur, seule sa clé calculée peut le faire, et elle passe par `ToStringOp` émis avant ;
`InstanceOf` — il lit `F.prototype`, que ES5.1 pose **non configurable** sur toute fonction, donc
jamais un accesseur (§12.9).

⚠️ **Si `to_host_value()` appelait `ToString`, on aurait une récursion C++ à travers la virtuelle
du pont** — une `Vm` imbriquée, `Interrupt` inconsultable pendant toute sa durée, imbrication non
bornée. **C'est exactement la porte que la décision 2 existe pour condamner**, et le dépôt a déjà
deux SIGSEGV par récursion. La coercition est donc un **opcode**, jamais un utilitaire.

**Cas d'ouverture obligatoire du jalon**, et il n'est pas décoratif :

```js
document.write({ toString: function () { document.write("<i>a"); return "<b>b"; } });
```

Les deux écritures, **dans l'ordre**, **sans une seule trame C++ de plus**. ⚠️ Il n'est écrivable
**que** parce que `write` déclare `ToString` sur son argument dans la table du pont (§13.7) : sans
porteur de cette spécification, il n'y avait que deux issues fausses — coercer tous les arguments
de toutes les méthodes (et `appendChild(n)` recevrait une chaîne), ou n'en coercer aucun (et
`document.write(42)` lèverait).

### 9.5 Le corollaire : un natif C++ ne peut JAMAIS appeler du JavaScript

C'est l'invariant qui rend la règle précédente vérifiable plutôt qu'aspirationnelle.

- Les arguments **et le receveur** d'un natif sont **déjà coercés** quand il les reçoit :
  `NativeEntry` porte une **spécification de coercition** pour `this` et pour chaque argument
  (`None`, `ToString`, `ToNumber`, `ToObject`), et c'est le **répartiteur** qui l'applique, avec le
  mécanisme du §9.4. La même énumération sert à `Foreign::arg_spec` (§13.1) : **un seul
  vocabulaire**, deux porteurs.
- Les intégrées qui prennent un **rappel** ne sont pas des natifs C++ : elles sont **écrites en
  JavaScript** (§12.3).
- `eval`, `Function`, `call` et `apply` ne sont ni l'un ni l'autre : le **répartiteur** les traite
  (§9.4, et §12.1 pour la table complète). Aucun natif ne rend une « trame à pousser » —
  `Completion` reste **fermé** à ce cas, délibérément.
- Vérification mécanique : `grep -rn "push_frame" src/` → `vm.cpp` seul. Elle reste **exacte**
  avec les quatre ci-dessus, puisque `push_frame` est privée de `Vm`.

```cpp
// src/web/js/native.hpp -- DÉCLARÉ ICI, et c'est la seule définition.
enum class Coerce : uint8_t { None, ToString, ToNumber, ToObject };
using Native = Completion (*)(Vm& vm, const Value& self, const Value* argv,
                              size_t argc, Interrupt& in);
struct NativeEntry {
  std::u16string_view nom;
  Native              fn;
  uint8_t             arite;
  Coerce              receveur;           // ToObject pour String.prototype.*, etc.
  std::array<Coerce, 7> arguments;        // 7 : Date.UTC et new Date(y,m,d,h,mi,s,ms)
  Coerce              reste;              // au-delà : Math.max(...), concat(...), push(...)
};
inline constexpr NativeEntry kNatives[] = { /* … */ };          // taille déduite (§6.3)
inline constexpr size_t kNativeCount = std::size(kNatives);
```

---

## 10. Le ramasse-miettes

**Marquage-balayage précis, monde arrêté, et UN SEUL POINT DE COLLECTE dans tout le programme.**

```cpp
class Tracer {
 public:
  void trace(Cell* c);          // no-op sur nullptr ; empile si non marquée
  void trace(const Value& v);
 private:
  friend class Heap;
  // ⚠️ PILE EXPLICITE, JAMAIS LA RÉCURSION. Deux SIGSEGV par récursion au J2,
  // et un graphe JS profond de 100 000 se fabrique en une ligne :
  //   var o={}; var p=o; for(var i=0;i<1e5;i++){p.n={}; p=p.n;}
  std::vector<Cell*> gris_;
};

class RootSource { public: virtual ~RootSource() = default;
                          virtual void trace_roots(Tracer& t) = 0; };      // PHASE 1
class WeakHolder { public: virtual ~WeakHolder() = default;
                          virtual void drop_unmarked() = 0; };             // PHASE 2

class Heap {
 public:
  [[nodiscard]] Str* new_string(std::u16string_view s);   // nullptr = plafond
  [[nodiscard]] Str* intern(std::u16string_view s);
  [[nodiscard]] Obj* new_object(Obj* prototype);
  [[nodiscard]] Arr* new_array(size_t n);
  [[nodiscard]] Obj* new_foreign(Foreign* c, ForeignRef payload, Obj* prototype);
  // ⚠️ QUATRE FABRIQUES DE Fun, UNE PAR FORME DU §6.2. La première rédaction n'en
  // déclarait qu'une : la colonne C++ entière du §12.1, `bind` et chaque méthode
  // du pont n'avaient aucun moyen d'être allouées, et deux tâches l'auraient
  // inventé chacune de leur côté. `new_foreign()` ne convient pas : il rend un
  // Obj*, et `typeof` doit rendre "function" par TEST DE TYPE (§6.2).
  [[nodiscard]] Fun* new_function(Chunk* ch, uint32_t entree, Obj* portee);
  [[nodiscard]] Fun* new_native(const NativeEntry* e, Obj* prototype);
  [[nodiscard]] Fun* new_bound(Fun* cible, Value this_lie, const Value* argv, size_t argc);
  [[nodiscard]] Fun* new_foreign_method(Foreign* c, ForeignRef payload, Str* nom);
  [[nodiscard]] Chunk* new_chunk();
  [[nodiscard]] Regex* new_regex(RegexProgram prog, uint8_t drapeaux);
  [[nodiscard]] Box*   new_box(Value prim, BoxClass k);

  // ⚠️ LA COMPTABILITÉ N'EST PAS SEULEMENT CELLE DES CELLULES. Les conteneurs
  // C++ derrière Obj (la table de propriétés), Arr (le vecteur dense), Chunk
  // (le bytecode) et Regex (le programme) vivent HORS du tas JS et
  // échapperaient au plafond -- puis RLIMIT_AS les tuerait, et avec
  // oom_score_adj = +500 c'est LE MOTEUR qui meurt. Tout ce qui grossit charge.
  [[nodiscard]] bool charge(size_t octets);
  void decharge(size_t octets);

  void add_root_source(RootSource*);   void remove_root_source(RootSource*);
  void add_weak_holder(WeakHolder*);   void remove_weak_holder(WeakHolder*);

  [[nodiscard]] bool pressure() const;   // lu par la boucle, JAMAIS par une allocation

  static constexpr size_t kSoftBytes = 32u * 1024u * 1024u;   // ⚠️ NON MESURÉES
  static constexpr size_t kHardBytes = 64u * 1024u * 1024u;

  // ⚠️ FRÈRE EXACT DE InputStream::set_compact_at_for_tests() : sans elle,
  // aucune fixture n'atteint le plafond et la branche « tas plein » n'a AUCUN
  // cas discriminant. C'est la spec qui l'exige, pas un confort.
  void set_limits_for_tests(size_t doux, size_t dur);
  [[nodiscard]] size_t live_bytes_for_tests() const;
  [[nodiscard]] size_t collections_for_tests() const;
  void set_gc_stress_for_tests(bool on);

  // LE SECOND POINT DE COLLECTE, HORS EXÉCUTION (§10.4 bis). PUBLIC, MAIS IL
  // REFUSE -- rend faux, ne collecte pas -- si une Vm quelconque de ce tas est
  // dans dispatch() : le compteur `en_execution_` est tenu par Vm à l'entrée et
  // à la sortie de dispatch(). ⚠️ PAS un `friend class bind::WindowHeap` : web/js
  // nommerait alors un type de web/bind, l'arête que le jalon interdit.
  [[nodiscard]] bool collect_when_idle();
 private:
  // ⚠️ collect_garbage() EST PRIVÉE, ET C'EST LE GARDE : un seul appelant DE
  // L'EXÉCUTION, dans le point de sûreté.
  friend class Vm;
  void collect_garbage();
  uint32_t en_execution_ = 0;
};
[[nodiscard]] bool is_marked(const Cell* c);
```

### 10.1 Les trois phases

1. **Marquage** — les `RootSource` enregistrés, dans l'ordre d'enregistrement, puis la fermeture
   transitive par la pile grise.
2. **Tables faibles** — `WeakHolder::drop_unmarked()`. ⚠️ **Après le marquage, avant le
   balayage, et l'ordre n'est pas commutatif** : avant le marquage elle libérerait des objets
   vivants, après le balayage elle lirait des cellules déjà libérées.
3. **Balayage** — parcours de la liste intrusive, `delete` du **type exact** (§6.2) de tout ce
   qui n'est pas marqué, `marked = false` sur le reste.

### 10.2 ⚠️ Les racines, exhaustivement — et les DEUX enracinements qu'on confond

**Phase 1, les sources :**

1. **`js::Vm::trace_roots()`** — la pile d'opérandes `[0, sp_)` (donc les arguments **déjà
   coercés**, qui y sont écrits en place, §9.2), chaque `Frame` (portée, `this`, chunk,
   `pc_reprise`, curseurs), l'exception en vol, et l'**objet global du document**.
2. **`bind::DomBridge::trace_roots()`** — `node_proto_`, `doc_proto_`, et les atomes en cache.
3. **`bind::WindowHeap::trace_roots()`** — le `Chunk` d'amorce des natifs auto-hébergés (§12.3),
   partagé par tous les documents de la fenêtre.
4. Rien d'autre. Aucune racine implicite, aucun `HandleScope`, aucun `Local<T>`.

⚠️ **DEUX ENRACINEMENTS, PAS UN, ET LES CONFONDRE COÛTE UN UAF.** L'argument « un seul point de
collecte ⇒ pas de `HandleScope` ⇒ pas de racine à se rappeler d'enregistrer » est **à moitié
faux** — et une des trois conceptions amont en a produit une occurrence dans ses propres dix
lignes. Le point unique supprime l'enracinement **transitoire** (une valeur qui doit survivre à
une allocation dans le même natif). Il ne supprime **pas** l'enracinement **persistant** : tout
pointeur de cellule tenu par un **membre C++** à travers plusieurs instructions.

**La règle, qui se vérifie à la relecture** :

> **Toute cellule tenue par un membre C++ est soit tracée dans un `trace_roots()`, soit derrière
> un `WeakHolder` — et le commentaire du membre dit lequel.**

**Le filet par `grep`, et il est GROSSIER** : la première rédaction le présentait comme une preuve,
et la revue l'a mesuré à **une forme de membre trouvée sur cinq** — il ratait `js::Value global_;`
(alors que `Value` porte un `Cell*` dans son union), tout **conteneur**
(`std::vector<js::Str*> atomes_`, que ce paragraphe exige pourtant de tracer), et la déclaration
groupée. Forme élargie, sur les **deux** modules :

```
grep -rnE 'js::(Obj|Str|Fun|Chunk|Arr|Regex|Box|Cell|Value)\b[^;=()]*_;' src/web/js/ src/web/bind/
```

**Elle reste un filet, pas une preuve.** La preuve est le §10.3 — le mode torture sous ASan sur
toute la campagne — et le §22 n° 6 ne doit citer que lui.

### 10.3 Le mode torture n'est pas facultatif

`set_gc_stress_for_tests(true)` collecte **à chaque frontière d'instruction**. **Toute** la
campagne `web_js_*` et `web_bind_*` est rejouée avec, sous ASan. C'est le seul moyen connu de
trouver une racine oubliée avant qu'un utilisateur ne la trouve, et le coût est un **drapeau**,
pas une compilation conditionnelle. ⚠️ **S'il n'est pas livré par la tâche qui livre le tas, il
ne sera jamais livré.**

### 10.4 Un nœud DOM meurt sous un enveloppeur vivant — la chaîne complète

**Qui, en production au J3, peut faire mourir un nœud ? UN SEUL chemin** : `element.textContent =
"…"` détruit les enfants **directs** un par un. ⚠️ **`removeChild` NE DÉTRUIT PAS** : il est écrit
en termes de `Mutation::remove()`, qui **détache** — c'est la sémantique DOM correcte, et c'est
ce qui rend `var d = p.removeChild(c); …; p.appendChild(d);` légitime.

1. `Mutation::destroy(n)` détache, **laisse les enfants vivants et détachés**, efface les entrées
   d'`id`, `++gen` (en sautant zéro), rend le créneau à `free_`.
2. `Document::alive(n)` devient faux : `gen` discordante.
3. Tout `get_property`/`set_property`/`call_method` sort à sa **première ligne** :
   `if (!doc_->alive(self)) return HostStatus::StaleHandle;`.
4. `map_status(StaleHandle)` → `ForeignStatus::Stale` → le pont **LÈVE** un `TypeError` (« nœud
   détruit »). **JAMAIS `undefined`** — rendre `undefined` ferait de la destruction d'un nœud un
   silence lisible.
5. `foreign_enumerate()` rend `Stale` **lui aussi** — c'est pour ça qu'il rend un statut et non un `bool`
   (§13.2).
6. **L'enveloppeur SURVIT** tant que JS le référence : `typeof n === "object"` reste vrai,
   `n === n` reste vrai, seule toute lecture ou tout appel lève. Il part au premier balayage.
7. Le créneau est recyclé en `gen+1` : la clé de la table d'enveloppeurs devient **différente**.

⚠️ **Le rebouclage de `gen` est ACQUIS DANS LE CODE, pas hypothétique.** `mutation.cpp` écrit
`++s.gen; if (s.gen == 0) s.gen = 1;` : **seul le cas zéro est gardé**. `free_` étant **LIFO**,
une boucle `p.textContent = "x"` recycle **le même créneau** à chaque tour ; après 2³² tours,
`gen` revient à 1 et **un vieil enveloppeur désigne le NOUVEAU nœud** — confusion d'identité, pas
faute mémoire, donc invisible à ASan comme à tout oracle structurel. Ordre de grandeur : dizaines
de minutes à quelques heures, sans aucune tuerie automatique.

**Tranché le 5 septembre 2026 : le correctif de trois lignes entre au J3.** À
`gen == UINT32_MAX`, l'index n'est **pas** repoussé dans `free_` : le créneau est retiré, un sur
quatre milliards, et l'affirmation « une enveloppe périmée n'est **jamais** servie pour un nœud
neuf » devient vraie pour toujours. Cas :
`web_dom_a_slot_at_max_generation_is_retired_not_recycled`, avec
`set_gen_for_tests()` pour l'atteindre sans quatre milliards de tours.

### 10.4 bis ⚠️ Collecter AVANT qu'un document neuf n'alloue

La première rédaction n'avait **aucun** point de collecte hors de `Vm::dispatch()`. Avec un tas
**par fenêtre** (§4.4), ça a une conséquence que le §4.4 ne nommait pas : tout ce qu'un document
neuf alloue **avant sa première instruction** — l'objet global, les prototypes, les fonctions
instanciées depuis l'amorce, puis la compilation du script — se fait sur un tas qu'aucune collecte
n'a vidé **depuis la fin du dernier script de l'onglet voisin**. Si celui-ci l'a laissé près du
plafond, majoritairement en déchets, `new_object()` rend `nullptr` **pendant le constructeur** de
`PageBindings`, qui n'a aucun canal pour le dire.

**Correctif, en deux lignes :**

1. **`Heap::collect_when_idle()`**, appelée par `WindowHeap` une fois en tête de la construction
   de `PageBindings`. Elle **refuse** si une `Vm` de ce tas est dans `dispatch()` — le compteur
   `en_execution_` rend la propriété « une collecte ne survient jamais pendant qu'un natif tient
   un `Cell*` nu » **vérifiée à l'exécution**, pas seulement par discipline. Vérifiable aussi par
   `grep` : `collect_when_idle` a **deux** appelants de production — `Vm::collecter_au_repos()`,
   son seul site dans la machine, dont `Vm::eval()` se sert en tête et sous pression seulement,
   **avant de compiler** (revue finale de la phase A, I2 : sans lui, un `Abort(Heap)` laissait le
   tas plein et chaque `eval()` suivant avortait **à la compilation**, qui alloue avant le point de
   sûreté), puis pour **recompiler** ou **rejouer la remontée** une fois après un refus (N1, §9.2) —,
   et `window_heap.cpp` (phase C). « Un seul point de sûreté » reste vrai **de l'exécution** — la même
   distinction que le §15.1 fait pour `Interrupt`.
2. **Un canal d'échec** : si, même après collecte, la construction ne peut pas allouer,
   `PageBindings` naît **dégradé** (`ready() == false`), et `HtmlPage` rend
   `ScriptOutcome::Aborted` (« tas de la fenêtre plein ») **au lieu de déréférencer un global nul**.

Cas : `web_bind_a_full_window_heap_yields_a_named_row_for_the_next_document` — deux documents,
remplir le tas depuis le premier, construire le second, vérifier une **rangée nommée** et pas un
SIGSEGV. Réserve : ne mord que si les plafonds sont atteints, et ils sont **non mesurés** (§16.1) ;
`set_limits_for_tests()` rend le cas écrivable aujourd'hui.

### 10.5 La table d'enveloppeurs est FAIBLE — le marché, dit en entier

**Ce que ça achète** : les cycles `JS → enveloppeur → fermeture → JS` sont ramassés — ils vivent
**entièrement dans le tas marqué-balayé**, parce qu'au J3 il n'existe **aucune arête DOM → JS**
(décision 5). Et surtout : une table **forte** garderait une enveloppe immortelle par nœud touché,
borné par `Document::kMaxNodes` = 2²⁰ ; `for (var i=0;i<200000;i++) document.createElement('div');`
en ferait une fuite dans un tas plafonné.

**Ce que ça coûte** : un état posé sur un enveloppeur que plus rien ne tient ne survit pas à une
collecte. **C'est précisément pourquoi les expandos sont interdits au J3** (§13.3) : la table
faible redevient *saine par construction*, un enveloppeur n'a plus aucun état à perdre, il est
intégralement reconstructible depuis le `NodeId`, et la purge cesse d'être observable.

⚠️ **La clé est la poignée EMPAQUETÉE, `gen` COMPRIS.** C'est la ligne la plus dangereuse du
module : avec `index` seul, un créneau recyclé rendrait l'**ancien** enveloppeur au **nouveau**
nœud, et chaque lecture serait plausible et fausse. `free_` étant LIFO, le recyclage est
**immédiat**, pas hypothétique.

### 10.6 ⚠️ Ce que ce ramasse-miettes NE fait PAS — une déclaration, pas un oubli

`host.cpp` promet en toutes lettres : *« le nettoyage récursif d'un sous-arbre entièrement
orphelin est précisément le travail du ramasse-miettes de web/bind, J3 »*, et `mutation.hpp`
annonce que l'appelant de production de `destroy()` est ce ramasse-miettes.

**Le J3 ne le livre pas, et refuse la seconde promesse comme mal posée.** *Un nœud DOM est vivant
parce qu'il est dans l'arbre, pas parce que JavaScript le pointe* : un GC JS qui détruirait les
nœuds non référencés par JS **effacerait la page**. Les deux tas ne sont pas reliés. Ce
ramasse-miettes collecte des **enveloppes**, jamais des nœuds — et `destroy()` gagne quand même
son appelant de production, par la chaîne `textContent`.

**Ce que ça coûte, chiffré et nommé** :

```js
for (var i = 0; i < 2e6; i++) document.createElement('div');   // ~10 % de kMaxSteps
```

Chaque nœud naît détaché, jamais inséré, jamais détruit. Les enveloppes se collectent proprement,
le tas JS reste plat, **et les créneaux `Document::Slot` ne reviennent jamais**. `kMaxNodes` = 2²⁰
est franchi ; au-delà, `create_element` rend `kNullNode` → `Throws` → exception → rangée visible,
**définitivement, pour toute la vie de la page, y compris pour l'analyseur**. Borné, nommé, jamais
silencieux — mais c'est un **coin enfoncé**, et il faut l'écrire.

**Et un ramasse-miettes de DOM est HORS DE PORTÉE de la couture du J2 — c'est le résultat honnête
de l'expérience que ce jalon monte.** Décider qu'un nœud est mort exige de partir de `doc.root()`
plus les enveloppes marquées et de balayer l'arène, donc un `Document&` ou un verbe d'énumération
neuf dans le pont. **`HostObject` a cinq virtuelles et aucune n'est `alive()` ni un itérateur. Le
protocole d'objet hôte du J2 est suffisant pour LIRE et MUTER, insuffisant pour RÉCOLTER.** Le
paragraphe de `host.cpp` doit être **corrigé à la tâche qui touche ce fichier** (§17.7).

Le chantier réel — GC de sous-arbres orphelins + nettoyage de la table d'identifiants +
appartenance à l'arbre dans `element_by_id` + durée de vie des expandos — forme **un seul chantier
à quatre symptômes**, et c'est un chantier de **J4**. Le J3 livre à la place : la borne nommée
ci-dessus ; le compteur `Document::node_count_for_tests()`, **qui existe déjà** ; et un cas
symétrique côté DOM — *N nœuds créés et lâchés, un GC, le compte de nœuds vérifié INCHANGÉ* —
sans lequel la fuite est invisible à toute la campagne.

---

## 11. `RegExp` — le second moteur

L'arbitrage du 5 septembre le met **dedans**. Ce n'est pas une ligne de la décision 1 : c'est un
compilateur de motifs, une machine de retour arrière, et une famille de dénis de service. Cette
section existe parce qu'**aucune des trois conceptions amont ne l'a traité** — toutes trois
raisonnaient sous l'hypothèse qu'il serait reporté.

### 11.1 Ce qui en dépend

`String.prototype.{match, replace, search, split}` prennent un motif. Les reporter aurait reporté
ces quatre-là avec eux, ou obligé à en livrer des demi-versions à argument chaîne — c'est-à-dire
la surface la plus trompeuse possible : une méthode qui existe, qui marche sur les cas simples, et
qui donne un résultat faux dès qu'on lui passe ce que tout le monde lui passe.

### 11.2 La grammaire — ES5.1 §15.10, entière

Disjonction · alternative · terme · assertions `^` `$` `\b` `\B` et anticipations `(?=…)`
`(?!…)` · quantificateurs `* + ? {n} {n,} {n,m}`, chacun **gourmand ou paresseux** · atomes :
caractère, `.`, échappements (`\d \D \w \W \s \S`, `\n \r \t \v \f \0`, `\cX`, `\xHH`, `\uHHHH`,
`\` + caractère de ponctuation), classes `[…]` et `[^…]` avec plages, groupes capturants,
non capturants `(?:…)`, et **rétro-références `\1`…`\9`**. Drapeaux : `g`, `i`, `m`. **Pas** `u`,
`y`, `s` — ils n'existent pas dans ES5.1, et un drapeau inconnu est une `SyntaxError` **nommée**.

**Quatre points de sémantique qui produisent du « plausible et faux » quand on les rate**, et qui
ont donc chacun leur cas :

1. **Les captures d'un groupe quantifié sont remises à `undefined` à CHAQUE itération**
   (§15.10.2.5, étape 4 de `RepeatMatcher`). Sans ça, `/(?:(a)|b)+/.exec("ab")[1]` rend `"a"` au
   lieu d'`undefined`.
2. **Une itération qui matche le vide au MÊME endroit échoue**, sinon `/(a*)*/ ` boucle pour
   toujours sur `"b"`.
3. **L'alternance est ORDONNÉE, pas la plus longue** : `/a|ab/.exec("ab")[0] === "a"`.
4. **Une rétro-référence vers une capture non définie matche le vide**, elle n'échoue pas.
5. ⚠️ **Le sort des captures d'une anticipation dépend de son signe** (ES5.1 §15.10.2.8) : celles
   d'un `(?=…)` **survivent** (seule la position est restaurée), celles d'un `(?!…)` sont
   **annulées**. Deux comportements opposés pour deux instructions qui ne diffèrent que d'un bit.
   `/(?=(a))/.exec("a")[1] === "a"` ; `/(?!(a))b/.exec("b")[1] === undefined`.
6. ⚠️ **Une anticipation réussie est ATOMIQUE** : ses points de choix internes sont **jetés**,
   on n'y revient jamais en arrière. `/(?=(a|ab))\1c/.test("abc") === false` — si `LookEnd` ne
   tronque pas la pile jusqu'à sa marque, ce motif rend `true`. C'est **le** piège classique d'un
   automate à pile explicite partagée, et il rend un résultat plausible et faux.

(La première rédaction n'en écrivait que quatre ; la revue du 6 septembre a ajouté les deux
derniers, rejoués. test262 §15.10 les attraperait, mais une règle s'écrit avant d'être testée.)

### 11.3 Le programme compilé, et la machine qui l'exécute

Le motif est compilé **une fois** en un programme d'instructions ; la machine est un automate à
retour arrière avec **pile explicite**.

```
Char u / CharCI u      Any                 Class k / NotClass k
Split x, y             Jump x              Save n
ResetCaps a, b         EmptyCheck r        SetCount r,n / LoopCount r,max,x
Bol / Eol              WordB / NotWordB    Backref n
LookStart pos|neg, x   LookEnd             Match
```

⚠️ **`{n,m}` n'est PAS déplié.** `a{1,1000}` déplié fait mille instructions ; `a{1,1000000}` fait
exploser le programme avant même de matcher. Un **registre de compteur** par quantificateur borné
garde le programme en O(taille du motif).

⚠️ **La pile de retour arrière est explicite, et c'est la même raison qu'au §9** : une machine de
retour arrière écrite récursivement meurt sur `/(((((…)))))/ ` ou sur une longue alternance. Le
dépôt a **deux SIGSEGV par récursion** à son actif. Les anticipations, qui sont des
sous-appariements, poussent une **marque** sur la même pile plutôt qu'un cadre C++ — et
`LookEnd` **tronque la pile jusqu'à cette marque** (point 6 du §11.2).

⚠️ **ET L'ANALYSEUR DU MOTIF, LUI AUSSI, DOIT ÊTRE BORNÉ — la première rédaction ne fermait que
le côté qui meurt EN SECOND.** Pour apparier `/(((…)))/` il faut d'abord le **compiler**. Et
`kMaxScriptBytes` ne protège de rien ici : `new RegExp(source)` compile un motif construit **à
l'exécution** — `new RegExp(new Array(1e6).join("("))` tient dans un script de quarante octets. Le
§24.6 désigne l'analyseur de motifs comme la cible de fuzz la plus rentable du jalon : **il
trouverait le troisième SIGSEGV par récursion du dépôt.** D'où deux bornes, à l'entrée :

| Borne | Valeur | Dépassement |
|---|---|---|
| `js::kMaxNestingDepth` (la **même** que l'analyseur de script et JSON, §5.5) | 256 niveaux de groupes | `SyntaxError` **nommée** |
| `js::kMaxPatternBytes` | 64 Ki unités de source de motif | `SyntaxError` **nommée** — avant toute analyse |

Cas obligatoire : `new RegExp(new Array(100001).join("("))` → refus nommé, **jamais un
plantage**, y compris sous `-O0` + ASan, où les trames sont bien plus grosses.

### 11.4 ⚠️ Le retour arrière catastrophique — l'écart avec la norme, déclaré

`/(a+)+b/.test("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa!")` demande 2³⁰ pas. Sur un processus à
`oom_score_adj = +500` qui n'a **aucune tuerie automatique**, ce n'est pas une lenteur : c'est un
cœur brûlé jusqu'à ce que l'utilisateur clique sur « Arrêter ».

**Deux bornes, et elles ne font pas la même chose :**

| Borne | Rôle |
|---|---|
| `Interrupt`, consulté **par pas de la machine de motifs** | garde le moteur **répondant** : la bande « Attendre / Arrêter » sort, l'utilisateur décide |
| `kMaxBacktrackSteps` **par appel d'appariement** | garde le moteur **fini** : au-delà, l'appariement lève une `Error` **nommée** (« expression régulière : budget de retour arrière épuisé »), donc une **rangée visible** |

⚠️ **La seconde est un écart délibéré avec ECMA-262**, qui exige que l'appariement termine avec un
résultat. Il est écrit ici, il est répété au §20, et le choix est assumé : **un refus nommé vaut
mieux qu'un moteur qui ne rend jamais la main**. C'est la même doctrine que
`TreeBuilder::kMaxProfondeur` et `Str::kMaxLength`. ⚠️ **`kMaxBacktrackSteps` est NON MESURÉE** ;
son relevé suit le protocole du §16, avec un corpus qui contient **au moins** `/(a+)+b/`,
`/(a|a)*b/` et `/(.*,)*x/`.

### 11.5 L'interruption d'un appariement : abandonner et rejouer, et pourquoi c'est SÛR ici

Un appariement est **une fonction pure** de (programme, sujet, index de départ). Interrompu, il
n'a donc **rien à reprendre** : il abandonne, le natif rend `Completion::Kind::Interrupted` — que
le répartiteur traduit en `Step::Interrupted` — et la passe suivante **réexécute la même
instruction de bytecode**, qui recommence l'appariement depuis le début.

⚠️ **C'est licite ICI et ça ne l'est PAS pour le script** (§15.3) : un script rejoué doublerait ses
mutations du DOM, un appariement rejoué ne fait rien de visible. **La condition qui rend ça vrai
doit être posée explicitement** :

> `lastIndex` n'est écrit **qu'après** un appariement complet et réussi. Aucune écriture, aucune
> allocation observable, aucun effet de bord ne précède la fin de l'appariement.

Sans cette règle, un `exec` interrompu à mi-chemin aurait déjà bougé `lastIndex` et le rejeu
partirait d'ailleurs. **Cas** : `web_js_regex_an_interrupted_match_restarts_from_the_same_index`.

Coût, déclaré : sous rafale continue de `Stop`, un appariement long ne converge pas — **le même
résidu, nommément, que la compilation** (§8), et il ne doit pas être présenté comme neuf.

### 11.6 Les littéraux, `lastIndex`, et l'identité

- Un littéral `/…/g` est compilé **à la compilation du script** ; son programme vit dans le
  `Chunk`. Chaque **évaluation** du littéral crée un **objet neuf** avec son propre `lastIndex`,
  comme ES5.1 l'exige depuis qu'il a corrigé ES3 sur ce point — deux évaluations partagent le
  programme, jamais l'état.
- `new RegExp(source, flags)` compile **à la construction** ; une erreur de motif lève une
  `SyntaxError` **là**, pas au premier appariement.
- `lastIndex` est une **propriété ordinaire, accessible en écriture** de l'objet, comme la norme
  l'exige — pas un champ caché.

### 11.7 La casse — et la table de données que ça oblige à embarquer

`/…/i` exige `Canonicalize` (§15.10.2.8), et `String.prototype.{toUpperCase,toLowerCase}` exigent
la conversion de casse d'Unicode. Aucune des deux ne peut se faire en ASCII sans **diverger en
silence** : un `toUpperCase()` qui laisse `« é »` et `« ß »` intacts rend un résultat parfaitement
lisible et faux — la classe de défaut que ce projet a décidé de ne jamais tolérer.

**Retenu : une table de casse GÉNÉRÉE, sur le patron exact de `src/web/html/entities.hpp`** — qui
est déjà, dans ce dépôt, une table de 2 231 entrées produite par `tools/vecteurs.py --entites`,
portant en tête l'URL amont, **le SHA-256 du fichier amont**, la date de conversion et le compte.
`src/web/js/case_table.hpp` suit la même forme, produit par `tools/vecteurs.py --casse` à partir
d'`UnicodeData.txt` et de `SpecialCasing.txt` : plages + deltas, `inline constexpr std::array`,
recherche dichotomique, **aucun constructeur global**.

**Une table est de la donnée, pas de l'implémentation** — c'est la nuance que le §3.2 du maître
écrit déjà pour les vecteurs de test, et `entities.hpp` en est le précédent dans `src/`.

⚠️ **Ce qui n'est PAS fait, et qui est écrit au §20** : les mappings **conditionnels** de
`SpecialCasing.txt` (sigma final, règles turques) ne sont pas appliqués — ES5.1 ne les demande pas
pour les variantes indépendantes de la locale, et `toLocaleUpperCase` est un alias de
`toUpperCase`.

---

## 12. La bibliothèque standard

### 12.1 La règle de partage : C++ ou JavaScript, et le critère est mécanique

> **Toute intégrée dont la définition ES5.1 peut exécuter du code utilisateur est écrite EN
> JAVASCRIPT. Les autres sont des natifs C++.**

Ce n'est pas une préférence de style : c'est le corollaire du §9.5. Un natif C++ qui voudrait
appeler un rappel devrait soit récurser dans la machine — ce que la décision 2 condamne — soit
devenir une machine à états écrite à la main, et il y en a une quinzaine.

| Écrites **en JavaScript** | Pourquoi |
|---|---|
| `Array.prototype.{forEach, map, filter, some, every, reduce, reduceRight, sort}` | elles appellent un rappel |
| `Array.prototype.{join, toString, toLocaleString}` | elles appellent `toString` sur chaque élément |
| `String.prototype.replace` (forme à fonction), `split` (forme à motif) | rappel, et boucle d'appariement |
| `JSON.stringify` (remplaçant, `toJSON`), `JSON.parse` (réviseur) | rappel |
| `Object.defineProperty`/`defineProperties`/`create` | elles **lisent** un objet descripteur, dont les champs peuvent être des accesseurs |

| Écrits **en C++** | Pourquoi |
|---|---|
| `Object.{keys, getOwnPropertyNames, getPrototypeOf, freeze, seal, preventExtensions, …}` | pure lecture de structure |
| `String.prototype.{charAt, charCodeAt, indexOf, slice, substring, trim, toUpperCase, toLowerCase, concat, …}` | pure manipulation de `Str` |
| `Number.prototype.{toFixed, toPrecision, toString(radix)}`, `parseInt`, `parseFloat`, `isNaN`, `isFinite` | pure arithmétique |
| `Math.*` | idem |
| `RegExp.prototype.{exec, test}` | §11 |
| `Date.prototype.*` | §12.6 |
| `encodeURIComponent` et sa famille | pure manipulation d'octets |

| **Ni l'un ni l'autre : le RÉPARTITEUR** | Pourquoi |
|---|---|
| `eval` (direct et indirect), `Function` / `new Function` | elles **compilent puis exécutent** : elles exigent le compilateur, et aucune intégrée en JavaScript ne peut l'appeler |
| `Function.prototype.call`, `.apply` | elles **appellent** une fonction avec un receveur et des arguments choisis à l'exécution ; `apply` sans `...` ne s'écrit pas en JavaScript sans `apply` lui-même, et il lit `length` et les index de son tableau, qui peuvent être des accesseurs |

Ces quatre-là sont reconnues par `vm.cpp`, qui pousse **lui-même** la trame (§9.4). Elles ne
rendent jamais une « trame à pousser » par `Completion` — ce canal reste **fermé** à un natif, et
c'est ce qui garde le `grep push_frame` exact. `bind` n'y est pas : c'est une **forme de cellule**
`Fun` (§6.2), allouée par `new_bound()` (§10), dont l'appel passe par le chemin ordinaire.

⚠️ **Les arguments d'un natif C++ arrivent DÉJÀ COERCÉS.** `NativeEntry` porte une spécification
par argument (`None`, `ToString`, `ToNumber`, `ToObject`), appliquée par le **répartiteur** avec
le mécanisme du §9.4. Un natif n'appelle donc jamais `ToString`, et la vérification est un
`grep` : `push_frame` n'apparaît que dans `vm.cpp`.

⚠️ **`Interrupt&` est dans la signature de TOUS les natifs**, y compris ceux qui n'en ont pas
besoin : un natif qui boucle (`String.prototype.{indexOf, toUpperCase, trim}`, `split` à
séparateur chaîne, `encodeURIComponent`, le sérialiseur de chaîne de `JSON.stringify`) ne **peut
pas** être écrit
sans l'avoir sous la main. **La discipline devient une signature** — c'est le même geste que
`Mutation` comme porte d'écriture unique du DOM.

### 12.2 Le refus nommé d'une intégrée absente — un message, pas une propriété

Forme retenue au §5.2, et la raison y est : **aucune entrée-souche n'est posée sur un prototype**,
parce qu'une souche est une propriété, qu'elle rendrait `if (Array.prototype.find)` vrai et
empêcherait le polyfill de s'installer. La table `inline constexpr` des noms postérieurs à ES5.1
(prototype, nom, édition qui l'introduit) n'est lue **que** par la rédaction du message d'un
`TypeError` « n'est pas une fonction » ou d'un `ReferenceError` sur un global. Taille déduite de
l'initialisateur (§6.3). Deux cas : `[].find(f)` lève un `TypeError` **qui nomme**
`Array.prototype.find` et le jalon ; `typeof Map === "undefined"` est **vrai** et ne lève rien.

### 12.3 Le `Chunk` d'amorce — écrit une fois, compilé une fois par fenêtre

La source des intégrées auto-hébergées vit dans `src/web/js/builtins_boot.cpp`, en un
`inline constexpr std::u16string_view` (donc **aucun constructeur global**). Elle est compilée
**une seule fois par fenêtre**, par **`bind::WindowHeap`** — et pas par `engine::JsRuntime`, qui
n'a pas le droit de nommer un `Chunk` — en un bytecode partagé, enraciné par
`bind::WindowHeap::trace_roots()`. Chaque document instancie ses **objets fonction** depuis ce
`Chunk` avec **sa** chaîne de portée — le bytecode est immuable et partageable, les fermetures ne
le sont pas.

⚠️ **Une erreur de syntaxe dans l'amorce est un défaut de construction, pas un défaut de page.**
Elle doit faire échouer un cas dédié au démarrage (`web_js_the_bootstrap_source_compiles`), jamais
apparaître comme une rangée dans une page d'utilisateur.

### 12.4 Les intrinsèques `%nom`

L'amorce a besoin de primitives que le langage n'expose pas (`%DefineOwn`, `%ArrayLength`,
`%RegexExecRaw`, `%ToStringRaw`…). Elles sont accessibles par la syntaxe `%nom(…)`, **activée par
un drapeau de compilation que seul le compilateur d'amorce pose**. Un script d'utilisateur qui
écrit `%DefineOwn` reçoit une erreur d'analyse ordinaire : `%` n'est pas un début d'identifiant.
Cas : `web_js_a_user_script_cannot_call_an_intrinsic`.

### 12.5 `JSON`

`JSON.parse` : un analyseur C++ **strict** (aucune extension : ni commentaire, ni virgule finale,
ni `NaN`), **itératif et borné en profondeur** par `kMaxNestingDepth` — un JSON profond est le
moyen le plus court de faire déborder une pile C++. Le **réviseur** est appliqué par la moitié
auto-hébergée.

`JSON.stringify` : la moitié auto-hébergée gère `toJSON`, le remplaçant et l'indentation ; la
sérialisation d'une chaîne (échappements, substituts isolés → `\uD800` littéral, comme ES5.1
l'exige) est un natif C++. **Détection de cycle obligatoire** → `TypeError`, jamais une récursion
infinie.

### 12.6 `Date` — l'heure locale, et la couture qui garde les tests déterministes

⚠️ **Hypothèse à confirmer à la relecture** (§26) : `Date` couvre l'**heure locale**, pas seulement
UTC.

```cpp
// src/web/js/clock.hpp
struct Clock {
  virtual ~Clock() = default;
  [[nodiscard]] virtual int64_t now_ms_utc() const = 0;
  [[nodiscard]] virtual int32_t utc_offset_minutes(int64_t t_ms) const = 0;
};
struct RealClock final : Clock { /* system_clock + localtime_r */ };
```

- ⚠️ **La `Platform` de `common/platform.hpp` (`sshos::Platform`) n'est PAS réutilisée**, bien
  qu'elle porte déjà `now()`. Elle porte
  aussi **`read_file()`** : l'injecter donnerait au moteur JavaScript une capacité de lecture de
  fichiers, dans le module dont la thèse entière est *« `eval("1+2")` se teste sans arbre, sans
  réseau, sans processus »*. Une couture étroite coûte quinze lignes ; une couture large coûte
  l'argument.
- **`RealClock` est l'argument par défaut du constructeur de `PageBindings`** (§13.6 — la
  première rédaction disait « du constructeur » sans en nommer aucun, et aucun constructeur déclaré
  n'avait ce paramètre). L'implémentation déterministe n'existe **QUE dans `tests/`** — c'est le
  patron que le §15.6 du maître impose, et le précédent est `GoldenPlatform`, qui vit dans
  `test_golden.cpp` et pas dans `src/`. ⚠️ Le défaut est rendu par `js::real_clock()`, une
  **statique locale de fonction**, jamais une globale (§3.3). Cas :
  `web_js_the_default_clock_is_the_real_one`.
- Le fuseau vient de l'environnement du processus moteur, via `localtime_r`. `tests/` le fige avec
  `TzGuard` — ⚠️ qui existe **déjà en deux copies** (`tests/test_golden.cpp:69`,
  `tests/test_session.cpp:122`, vérifié par `grep -rn "class TzGuard" tests/`), et dont les deux
  copies ont **déjà commencé à diverger**. **Le partager, pas en écrire une troisième.** (La
  première rédaction attribuait ce constat « au maître », qui nomme `TzGuard` une fois et ne dit
  rien de copies : une **citation inventée**, le défaut n° 2 du J2, dans le document qui dit ne pas
  le répéter. Le fond était juste ; l'autorité invoquée ne l'était pas.)
- **Aucune base de fuseaux n'est embarquée.** Si `/etc/localtime` est absent, le décalage est nul
  et `getTimezoneOffset()` rend `0` — observable, pas silencieux.
- L'analyse de dates couvre le format **ISO 8601 d'ES5.1 §15.9.1.15** ; les autres formats sont
  « dépendants de l'implémentation » dans la norme, et ici ils rendent `NaN` — **la valeur que la
  norme prévoit**, donc pas un écart.

### 12.7 `Math.random` — le premier appelant de production de la couture d'aléa

Le §15.6 du maître **annonce** un `RandomSource` neuf, dont l'implémentation déterministe doit
vivre **uniquement dans `tests/`**. Vérifié : **le symbole n'existe nulle part dans le dépôt
aujourd'hui.** Le J3 est le jalon qui le crée et lui donne son premier appelant.

```cpp
// src/web/js/random.hpp
struct RandomSource { virtual ~RandomSource() = default;
                      [[nodiscard]] virtual uint64_t seed() = 0; };
struct KernelRandom final : RandomSource { /* getrandom(2) */ };
```

**Une graine par document**, puis un générateur déterministe à partir d'elle. Un appel système par
document, pas un par `Math.random()` ; et un test qui pose la graine obtient une suite
**reproductible**, ce qu'un tirage direct ne donnerait jamais. ⚠️ **Le seam d'aléa est dangereux**
(le maître le dit) : l'implémentation réelle est le **défaut**, la déterministe n'existe que dans
`tests/`, et un cas assère que le défaut est bien la source du noyau
(`web_js_the_default_random_source_is_the_kernel_one`). Le défaut est `js::kernel_random()`,
statique locale de fonction, **second paramètre à défaut du constructeur de `PageBindings`**
(§13.6).

### 12.8 `console`

`console.log`, `.warn`, `.error`, `.info` écrivent dans un **anneau borné** porté par
`PageBindings` — jamais dans le `Journal` du démon, que `web/engine` ne peut pas atteindre (§18).
`kMaxLogLines = 256` (la 257ᵉ chasse la 1ʳᵉ), `kMaxLogLineBytes = 4096` (tronqué avec « … »), et
`log_dropped_for_tests()` compte ce qui est tombé. La chaîne est : anneau UTF-16 → `take_log()` →
une **virtuelle sur `Page`** → `RendererCore` écrit au `Journal`. La virtuelle évite un
`dynamic_cast<HtmlPage*>` en production — exactement le raisonnement qui a rendu
`row_of_fragment()` virtuelle au J2.

⚠️ **Sans la borne, une boucle qui journalise détruit le mode lecture** — c'est la décision 6, et
elle est mécanique ici, pas une consigne.

### 12.9 Les attributs porteurs des propriétés intégrées

Une seule colonne de ce tableau protège un invariant de sûreté, et c'est pour elle qu'il existe :
**une propriété non configurable ne peut pas devenir un accesseur**, donc un natif C++ qui la lit
ne peut pas, par elle, se retrouver à exécuter du JavaScript (§9.5).

| Propriété | `writable` | `enumerable` | `configurable` | Ce qui dépend de l'attribut |
|---|---|---|---|---|
| `lastIndex` d'une `RegExp` | oui | non | **non** | `RegExp.prototype.exec`, natif C++, la lit et l'écrit ; configurable, elle pourrait devenir un accesseur JS |
| `prototype` d'une fonction | oui | non | **non** | `instanceof` la lit sans entrer dans la table du §9.4 |
| `length` d'une fonction | non | non | non | — |
| `length` d'un tableau | oui | non | **non** | la sémantique magique d'`Arr` (§6.2) |

Un cas par ligne : `Object.defineProperty(re, "lastIndex", {get: f})` lève un `TypeError`, etc.

---

## 13. Le pont — `web/bind`

**`web/js` DÉCLARE SA PROPRE interface étrangère ; il n'emprunte pas celle de `web/dom`.** C'est
le point que le J2 a laissé ambigu : `host.hpp` dit de `HostObject` qu'il est « l'interface
abstraite qu'un futur pont implémenterait », mais `web/js` **ne peut pas la nommer**. **Deux
interfaces abstraites se font donc face, et `web/bind` est le seul endroit où elles se touchent.**

### 13.1 La moitié « moteur » — `src/web/js/foreign.hpp`

```cpp
// ⚠️ 64 BITS OPAQUES, ET C'EST LA RÉPONSE À LA QUESTION DU JALON. `web/js` ne
// les interprète JAMAIS. Que dom::NodeId fasse exactement 64 bits est un fait
// de web/bind, PAS de web/js.
// Un void* aurait marché et aurait été PIRE : un pointeur périmé n'est pas
// détectable, une poignée {index, gen} l'est.
struct ForeignRef { uint64_t bits = 0;
                    [[nodiscard]] constexpr bool is_set() const { return bits != 0; }
                    bool operator==(const ForeignRef&) const = default; };

// ⚠️ SIX VALEURS, MIROIR EXACT DE dom::HostStatus, ET LA CORRESPONDANCE EST
// ÉCRITE UNE FOIS, DANS web/bind, PAR UN switch -Wswitch -Werror.
enum class ForeignStatus : uint8_t { Ok, NoSuchProperty, NotWritable, Stale, WrongType, Throws };

class Foreign {
 public:
  virtual ~Foreign() = default;
  // NON-const, LES TROIS PREMIÈRES : `get` ALLOUE (elle fabrique l'enveloppe du
  // nœud que firstChild rend). Une const ici mentirait.
  [[nodiscard]] virtual ForeignStatus foreign_get(Vm&, ForeignRef, Str* nom, Value& out) = 0;
  [[nodiscard]] virtual ForeignStatus foreign_set(Vm&, ForeignRef, Str* nom, Value v) = 0;
  [[nodiscard]] virtual ForeignStatus foreign_call(Vm&, ForeignRef, Str* nom,
                                           const Value* argv, size_t argc, Value& out) = 0;
  // ⚠️ IL REND UN STATUT, PAS UN bool : property_names()/method_names() rendent
  // `{}` sur une poignée morte, donc un bool ferait de `for (var k in
  // noeud_detruit)` ZÉRO ITÉRATION SANS EXCEPTION -- le seul des quatre verbes
  // à devenir inerte au lieu de lever. Et l'oracle O5 est structurellement
  // aveugle à ce trou : son équivalence est VACUEMENT vraie sur un mort.
  // DEUX VECTEURS, PAS UN, ET C'EST host.cpp QUI LE DÉCIDE : `get` rend
  // NoSuchProperty sur "appendChild" et `call` rend NoSuchProperty sur
  // "nodeType". Un vecteur unique rendrait l'oracle O7 faux sur CHAQUE nom.
  [[nodiscard]] virtual ForeignStatus foreign_enumerate(ForeignRef, std::vector<Str*>& proprietes,
                                                std::vector<Str*>& methodes) = 0;
  // ⚠️ LA COERCITION DES ARGUMENTS D'UNE MÉTHODE ÉTRANGÈRE, ET LA PREMIÈRE
  // RÉDACTION N'AVAIT AUCUN PORTEUR POUR ELLE. Une méthode du pont n'est pas un
  // NativeEntry : sans cette virtuelle, le répartiteur ne pouvait que tout
  // coercer (et appendChild(n) recevrait une chaîne) ou rien (et
  // document.write(42) lèverait). Consultée par le RÉPARTITEUR (§9.4) AVANT de
  // pousser la trame de coercition -- jamais par le pont lui-même, qui
  // n'appelle jamais de JavaScript (§13.4). Même vocabulaire que NativeEntry.
  [[nodiscard]] virtual Coerce arg_spec(ForeignRef self, Str* nom, size_t i) const = 0;
  [[nodiscard]] virtual std::u16string_view last_error() const = 0;
  [[nodiscard]] virtual std::string_view class_name() const = 0;
};
```

**Ordre de résolution d'un `get`** : propriétés propres → `foreign_class()->foreign_get()` → si
`NoSuchProperty`, **chaîne de prototypes** → `undefined`. C'est **exactement** ce pour quoi
`HostStatus::NoSuchProperty` a été créé au J2 (« sans elle l'interprète ne peut pas remonter une
chaîne de prototypes et `in` ne marche pas ») : elle veut dire **continue**, et n'est **jamais**
rendue au script.

### 13.2 La moitié « liant » — `DomBridge`

**Les seuls fichiers du dépôt qui incluent à la fois `web/js` et `web/dom` sont sous
`src/web/bind/`.** La première rédaction disait « `dom_bridge.hpp` seul » : **faux**, et le §13.6
la contredisait — `PageBindings` tient `dom::DomHost host_` **et** `js::Vm vm_` **par valeur**, donc
`bindings.hpp` voit les deux côtés aussi. (Mesuré par la revue : le compte **forcé** est de deux
en-têtes, `dom_bridge.hpp` et `bindings.hpp` ; `convert.hpp` peut s'en passer par déclarations
anticipées, et les `.cpp` y entreront de toute façon.) ⚠️ **Cette phrase n'est vérifiée par rien**
dans `couches.py`, qui raisonne par couche et jamais par fichier : elle vaut la commande n° 6 du
§25.3, ou elle n'est qu'une phrase.

```cpp
class DomBridge final : public js::Foreign, public js::RootSource, public js::WeakHolder {
 public:
  // ⚠️ `dom::HostObject&`, PAS `dom::DomHost&`, ET DEUX RAISONS :
  //  (a) la répartition est DYNAMIQUE, donc la vtable de DomHost est vivante ;
  //  (b) le pont se teste contre un FAUX hôte, sans Document : `HostObject`
  //      gagne enfin une SECONDE implémentation, ce qu'une interface abstraite
  //      doit avoir pour prouver qu'elle en est une.
  // ⚠️ ET CE N'EST PAS UNE PREUVE QUE LA COUTURE DU J2 SUFFISAIT : elle suffit
  // pour LIRE et MUTER, pas pour RÉCOLTER (§10.6).
  DomBridge(js::Heap& tas, dom::HostObject& hote, dom::NodeId noeud_document);

  [[nodiscard]] js::Obj* wrapper_for(dom::NodeId n);    // IDENTITÉ : body === body
  void trace_roots(js::Tracer&) override;               // node_proto_, doc_proto_, atomes_
  void drop_unmarked() override;                        // la table FAIBLE

  // LES DEUX MOITIÉS DE LA POIGNÉE : static, PURES, testées par ALLER-RETOUR
  // sur un NodeId fuzzé.
  // ⚠️ kNullNode -> bits == 0, donc ForeignRef::is_set() et NodeId::valid()
  // disent la même chose SUR LES POIGNÉES QUE LE PONT PRODUIT. Elles ne le
  // disent PAS sur un NodeId{5,0} fabriqué à la main : pack le rend non nul.
  // La forme sûre est donc `unpack(r).valid()`, jamais `r.is_set()`.
  static_assert(sizeof(dom::NodeId) == 8);
  [[nodiscard]] static constexpr js::ForeignRef pack(dom::NodeId n);
  [[nodiscard]] static constexpr dom::NodeId    unpack(js::ForeignRef r);
};
```

⚠️ **L'identité est obligatoire, pas un confort.** `document.body === document.body` doit être
**vrai** : sans internement des enveloppes, deux lectures rendraient deux objets et **toute page
qui compare des nœuds** — le motif le plus courant du DOM — partirait en silence.
`wrapper_for()` rend `nullptr` si le tas est au plafond, et **l'appelant DOIT le propager**.

**La table de traduction `HostStatus → ForeignStatus`**, `switch` exhaustif, écrite **une fois**,
dans `convert.cpp` :

| `dom::HostStatus` | `js::ForeignStatus` | Ce que la machine en fait |
|---|---|---|
| `Ok` | `Ok` | valeur posée |
| `NoSuchProperty` | `NoSuchProperty` | **remonte la chaîne de prototypes**, puis `undefined` |
| `NotWritable` | `NotWritable` | ES5.1 non strict : affectation **ignorée**, aucune exception |
| `StaleHandle` | `Stale` | `TypeError: nœud détruit` |
| `WrongType` | `WrongType` | `TypeError: argument invalide pour <nom>` |
| `Throws` | `Throws` | `Error: <nom> a échoué` (quota, `kMaxNodes`, hiérarchie) |

### 13.3 ⚠️ Deux tables, pas une : le sens `set` doit être tranché

`DomHost::set_property` rend `NoSuchProperty` pour **tout** nom hors liste : `body.foo = 1` tombe
droit dedans. En **lecture**, `NoSuchProperty` veut dire « continue ». En **écriture**, il n'a
**pas** de sens naturel.

**Décision : les propriétés d'expansion sur un enveloppeur de nœud sont INTERDITES au J3.**
`DomBridge::foreign_set` sur un nom inconnu rend `Throws`, avec le message « propriété inconnue sur Node :
les propriétés d'expansion n'existent pas au jalon 3 ».

**La raison est structurelle** : la table d'enveloppeurs est **faible** (§10.5), donc un expando
posé sur un enveloppeur que plus aucune variable JS ne tient **s'évaporerait au premier
balayage** — `n.deja_vu = true; n = null; /* GC */ document.firstChild.deja_vu` rendrait
`undefined` sur un nœud parfaitement vivant, **sans exception, sans journal, sans rangée**. C'est
exactement la classe de défaut que ce projet a décidé de ne jamais tolérer. Le jour où les
expansions sont voulues — J7, où `node._handlers` devient obligatoire — la rétention forte
conditionnelle s'écrit **avec** son producteur.

### 13.4 La conversion, et la coercition qui n'est PAS dans le pont

```cpp
// LE VARIANT DU J2 -> LA VALEUR DU J3. Visiteur écrit avec `sshos::overloaded`
// (common/overloaded.hpp, RÉUTILISÉ -- jamais recopié), SANS `default` ni
// `auto&&` : une alternative de plus dans HostValue NE COMPILE PLUS.
// ⚠️ IL REND UN STATUT : wrapper_for() peut rendre nullptr au plafond du tas, et
// `Value::object()` promet JAMAIS nullptr. Sans ce canal, un firstChild rendrait
// `undefined` sous pression mémoire -- un DOM plausible et faux -- ou poserait
// une cellule nulle que le marqueur déréférencerait.
[[nodiscard]] js::ForeignStatus from_host_value(DomBridge&, const dom::HostValue&, js::Value&);

// ⚠️ TOTAL, SANS EFFET DE BORD, ET IL N'APPELLE JAMAIS DE JAVASCRIPT.
// Un Obj qui n'est PAS une enveloppe de nœud -> WrongType. POINT. (§9.4)
[[nodiscard]] js::ForeignStatus to_host_value(DomBridge&, const js::Value&, dom::HostValue&);
[[nodiscard]] js::ForeignStatus map_status(dom::HostStatus);
```

### 13.5 Le codec de frontière — feuille, pur, fuzzable seul

```cpp
// src/web/bind/text.hpp -- n'inclut que common/utf8.hpp.
// LA FRONTIÈRE DE LA DÉCISION 4. Ici, et nulle part ailleurs.
// ⚠️ UNE DEMI-PAIRE DE SUBSTITUTION ISOLÉE ("\uD800") DEVIENT U+FFFD. Sans
// cette règle, document.write injecterait de l'UTF-8 invalide dans InputStream,
// dont les 77 états supposent un flux DÉJÀ décodé et valide -- et
// common/utf8.hpp refuse déjà [D800,DFFF] à l'encodage. Deux codecs qui
// divergent sur ce qu'est un scalaire valide est le défaut que common/utf8.hpp
// existe pour avoir fermé UNE fois.
[[nodiscard]] std::u16string to_utf16(std::string_view utf8);
[[nodiscard]] std::string    to_utf8(std::u16string_view s);
```

Cas : `web_bind_a_lone_surrogate_reaches_the_dom_as_fffd`.

### 13.6 La surface que `web/engine` voit

```cpp
// src/web/bind/bindings.hpp
// TERNAIRE... QUINAIRE, COMME `WriteOutcome` EST TERNAIRE, ET POUR LA MÊME
// RAISON : « ça a raté » et « on m'a coupé » n'ont pas la même suite chez
// l'appelant. Un bool ferait reprendre l'analyse sur un script coupé au milieu
// de ses écritures.
struct ScriptOutcome {
  enum class Kind : uint8_t {
    Completed,    // allé au bout, aucune exception non rattrapée
    Threw,        // exception non rattrapée   -> rangée visible
    Interrupted,  // Interrupt::stopped()      -> REPRENABLE. NE PAS reprendre l'analyse.
    Aborted,      // tas plein, budget épuisé, script trop gros -> NON reprenable
    Refused,      // <script src> : aucun réseau avant le J5a -> rangée visible
  };
  Kind kind = Kind::Completed;
  std::string message;   // UTF-8, VIDE ssi Completed, DÉJÀ borné
};

class PageBindings {
 public:
  // ⚠️ IL PREND LE CROCHET, PAS L'ANALYSEUR, et c'est ce qui interdit
  // STRUCTURELLEMENT l'arête `web/bind -> web/html` : le pont ne connaît de
  // document.write que la SIGNATURE `dom::DomHost::WriteHook`, exactement
  // l'intention pour laquelle write_outcome.hpp a été posé sous web/dom au J2.
  // ⚠️ `bind::WindowHeap&`, PAS `js::Heap& + Chunk*` : c'est HtmlPage qui
  // construit cet objet, et `web/engine` N'A PAS LE DROIT DE NOMMER `web/js`
  // (§4.1). Un paramètre de type js::Heap obligerait engine::JsRuntime à
  // publier un accesseur dont le TYPE DE RETOUR viendrait de web/js -- l'arête
  // interdite, creusée par la porte de derrière.
  //
  // ⚠️ LES DEUX COUTURES DE DÉTERMINISME ONT ICI LEUR POINT D'INJECTION, et la
  // première rédaction n'en avait aucun (§12.6, §12.7). Les défauts sont des
  // STATIQUES LOCALES DE FONCTION, jamais des globales (§3.3).
  //
  // ⚠️ EN TÊTE, il appelle tas_fenetre.collect_when_idle() (§10.4 bis). S'il ne
  // peut pas allouer l'objet global ou les prototypes même après, il naît
  // DÉGRADÉ : ready() est faux, et HtmlPage rend ScriptOutcome::Aborted (« tas
  // de la fenêtre plein ») au lieu de déréférencer un global nul.
  PageBindings(WindowHeap& tas_fenetre, dom::Document& doc,
               dom::DomHost::WriteHook write,
               const js::Clock& horloge = js::real_clock(),
               js::RandomSource& alea = js::kernel_random());
  [[nodiscard]] bool ready() const;
  [[nodiscard]] ScriptOutcome run_script(std::string_view utf8, std::string_view src_attr,
                                         dom::NodeId element, Interrupt& in);
  // REPREND un script laissé par Interrupted, À L'INSTRUCTION EXACTE.
  // ⚠️ Ne recompile pas et ne rejoue AUCUNE mutation déjà faite.
  [[nodiscard]] ScriptOutcome continue_script(Interrupt& in);
  [[nodiscard]] bool script_in_flight() const;
  void abandon();                                  // navigation, redémarrage d'encodage
  [[nodiscard]] size_t take_log(std::vector<std::string>& out_utf8);
  static constexpr size_t kMaxScriptBytes = 1u << 20;
 private:
  dom::DomHost host_;    // <- LE CONSTRUCTEUR DE PRODUCTION DE DomHost
  js::Vm       vm_;      // un par document
  DomBridge    pont_;
};
```

**Ce que `document.write` demande au pont : RIEN.** `DomBridge::foreign_call` route `"write"` vers
`hote_.call_method(self, "write", args, out)` comme n'importe quelle autre méthode ; c'est
`DomHost` qui appelle le crochet, et c'est `HtmlPage` qui l'a posé. **Le pont n'a aucun cas
particulier pour `document.write`** — c'est la preuve que la couture du J2 était la bonne sur ce
point-là.

### 13.7 L'élargissement de `DomHost` — six verbes, chacun avec sa raison

`property_names()` rend aujourd'hui la **même** liste pour tous les genres —
`{nodeType, nodeName, parentNode, firstChild, nextSibling, textContent}` — et `method_names()`
rend `{appendChild, removeChild, createElement, write}` pour Document,
`{getAttribute, setAttribute, appendChild, removeChild}` pour Element.

| Ajout | Verbe DOM sous-jacent | Raison |
|---|---|---|
| propriétés `body`, `head` sur Document | `Document::body()` / `head()` | **sans `body`, le critère du jalon est inatteignable** : le script minimal est `document.body.appendChild(…)`. 2ᵉ appelant de production de `head()` |
| `getElementById(id)` | `Document::element_by_id()` | 2ᵉ appelant de production, **et c'est lui qui rend atteignables les deux résidus du §17.2** — le J3 est le jalon où ce défaut doit être trouvé, pas caché |
| `createTextNode(data)` | `Mutation::create_text()` | 2ᵉ appelant de production ; `appendChild(document.createTextNode(x))` est le second motif le plus courant après `textContent` |
| `insertBefore(neuf, ref)` | `Mutation::insert_before(p, c, before != kNullNode)` | ferme une orpheline qui est une **VALEUR** sans producteur |
| `removeAttribute(nom)` | `Mutation::remove_attribute()` **à écrire** | la spec du J2 le demande nommément « au J3, **avec** son appelant » |
| — | — | ⚠️ **le plus faible du lot est `insertBefore`** : si l'implémenteur doit couper une ligne du jalon, c'est celle-là |

**La table de coercition du pont** — ce que `DomBridge::arg_spec()` rend, `inline constexpr`,
jumelle des deux tables de `DomHost` et étendue **avec** elles :

| Méthode | Argument 0 | Argument 1 | Pourquoi |
|---|---|---|---|
| `write` | `ToString` | — | `document.write(42)` est courant ; et c'est ce qui rend le cas d'ouverture du §9.4 écrivable |
| `createElement`, `createTextNode`, `getElementById`, `getAttribute`, `removeAttribute` | `ToString` | — | `host.cpp` exige un `std::string` |
| `setAttribute` | `ToString` | `ToString` | `setAttribute('width', 100)` est courant |
| `appendChild`, `removeChild` | **`None`** | — | l'argument **doit** rester une enveloppe de nœud ; le coercer en ferait `"[object Node]"` |
| `insertBefore` | `None` | `None` | idem |

Deux témoins d'O7 : `document.write(42)` écrit `"42"` ; `appendChild(n)` ne coerce **pas**.

⚠️ **Les deux tables ET les verbes s'étendent ENSEMBLE, sinon O5 casse** — et O5 reste le bon
filet. Le fuzzeur d'O5 les couvre sans qu'on touche à sa graine.

**Ce que le pont ajoute PAR-DESSUS `DomHost`, et qu'il faut déclarer** : `document.currentScript`,
`console`, `window` (= le global). Ces noms ne sont **pas** annoncés par
`DomHost::property_names()`, donc **O5 ne les couvre pas**. ⚠️ **Et O7 non plus, pour deux des
trois** : `console` et `window` sont des propriétés de l'**objet global**, elles ne traversent
jamais `Foreign::foreign_get`, donc un oracle défini sur `DomBridge` ne peut **structurellement**
pas les voir — elles ont leur cas propre (`web_bind_the_global_carries_console_and_window`). Seule
`currentScript` passe par le pont : c'est un **membre `NodeId` de `DomBridge`** intercepté dans
`foreign_get`, **jamais** une propriété propre posée sur l'enveloppe, que la table faible du §10.5
évaporerait. O7 la porte comme l'exception nommée de son second sens (§24.4).

### 13.8 ⚠️ L'angle mort que le J3 crée dans `atteignabilite.py`

Le dossier du J2 dit que l'outil **nomme** aujourd'hui les cinq virtuelles de `DomHost` — non pas
malgré la vtable, mais **parce que** la vtable est morte et que `--gc-sections` la jette. **Au J3,
`web/bind` construit un `DomHost` : la vtable devient vivante, et les cinq virtuelles
DISPARAÎTRONT de la sortie de l'outil.**

**Une ligne qui disparaît de cette sortie n'est PAS une preuve d'appelant.** Ici elle en est une,
mais **pour une raison qui doit être écrite au rapport de tâche**, sinon le J4 relira ce delta et
conclura de travers. Le filet de remplacement est **O7** (§24.4).

---

## 14. Le point de branchement, et la réentrance

### 14.1 Le chemin complet — dix maillons, vérifiés dans le code du J2

Source : `<body><p>a<script>document.write("<b>gras")</script>b</p></body>`.

```
[1] HtmlPage::layout(cols, in) -> parser_->pump(in)
      Le RAII `Marque` pose in_pump_ = true à l'entrée du corps.
[2] TreeBuilder::accept(</script>) -> Action::RunScript
      pump() pose suspended_ = true, appelle in_.push_insertion_point() (le point
      naît à pos_, DEVANT la queue « b</p></body> » NON consommée) et REND LA MAIN.
      Le destructeur de `Marque` remet in_pump_ = false.
      ⚠️ C'EST CETTE LIGNE-LÀ QUI REND TOUT LE RESTE POSSIBLE.
[3] HtmlPage::layout(), branche de REPRISE en TÊTE de boucle
      js_->run_script(ps.text, ps.src, ps.element, in)
[4]   bind::PageBindings : to_utf16(utf8) -> Compiler::compile() -> Chunk*
[5]   js::Vm::dispatch(in) : boucle de répartition, point de sûreté en tête
[6]     GetProp "write" sur l'enveloppe du document
          -> DomBridge::foreign_get(vm, pack(doc_), atome_write, out)
             -> out = Value::function(new_foreign_method(this, pack(doc_), atome_write))
             (`atome_write` : un des atomes en cache que trace_roots() trace, §10.2)
[7]     CallMethod : DomBridge::arg_spec(pack(doc_), atome_write, 0) -> ToString,
          donc coercition de l'argument D'ABORD, EN PLACE dans la pile (§9.2, §9.4), puis
          -> DomBridge::foreign_call(vm, pack(doc_), atome_write, argv, 1, out)
[8]            to_utf8(*argv[0].as_str())      <- LA FRONTIÈRE DE LA DÉCISION 4
               hote_.call_method(doc_, "write", {HostValue{std::string}}, out)
                 ^ VIRTUELLE, PAR LA BASE : c'est ici que la vtable de DomHost
                   cesse d'être jetée par --gc-sections
[9]              DomHost::call_method, branche "write" : NodeKind::Document, arité,
                 as_string, puis `if (!write_) return Throws;` -> write_(s)
[10]               HtmlParser::document_write : in_pump_ == FAUX -> PAS de refus
                     InputStream::write_at_insertion_point("<b>gras")
                       insertion_points_ non vide      -> pas NoInsertionPoint
                       written_ + 7 <= kMaxWrittenBytes -> pas Quota
                       insert_at(points.back(), s)
                         ⚠️ ET LE POINT AVANCE DE 7 (`if (ip >= at) ip += size`)
                         ⚠️ compact() en queue : NO-OP au seuil de production (§27.1)
                       -> WriteOutcome::Written
      déroulement : Written -> HostStatus::Ok -> HostUndefined -> Value::undefined()
[11] Fin du script -> ScriptOutcome::Completed
      note_script_outcome(ps.element, o)   <- lecteur de PendingScript::element
      parser_->resume_after_script()       : pop du point + revalidate (CORRIGÉE, §17.1)
      pump() reprend et tokenise « <b>gras » PUIS « b</p></body> ».
      Le théorème `at >= pos_` a tenu parce que RIEN n'a consommé entre le push et le pop.
```

### 14.2 Le corps exact de `HtmlPage::layout()`

```cpp
Halt HtmlPage::layout(uint16_t cols, Interrupt& in) {
  cols_ = cols;
  while (!parse_done_) {
    // ⚠️ CE TEST PRÉCÈDE pump(), ET C'EST LA MOITIÉ DU CHEMIN DE REPRISE.
    // Après un Halt::Stopped rendu AU MILIEU d'un script, suspended_ est encore
    // vrai : appeler pump() ici ne ferait qu'incrémenter reentry_refusals_ --
    // un compteur conçu pour rendre VISIBLE un resume_after_script() oublié
    // deviendrait du BRUIT sur chaque reprise, et le seul signal de gel
    // silencieux du module serait perdu.
    // C'est aussi le SEUL APPELANT DE PRODUCTION de HtmlParser::suspended(),
    // et il n'est PAS de la cérémonie.
    if (parser_->suspended()) {
      const bind::ScriptOutcome o = lancer_ou_reprendre(in);
      if (o.kind == bind::ScriptOutcome::Kind::Interrupted) {
        // ⚠️ RETOUR IMMÉDIAT, SURTOUT PAS UN `break`. Passer par la fin du corps
        // de boucle exécuterait maybe_restart_encoding(), qui appelle
        // mut_.clear_children(doc_.root()) puis parser_.emplace(...) : l'arbre
        // est VIDÉ sous un script suspendu, chaque enveloppe du pont désigne un
        // nœud détaché (clear_children -> remove() -> DÉTACHE SANS toucher gen,
        // donc les poignées restent VALIDES), et le script reprendrait en mutant
        // un arbre que plus personne ne peint. Rien ne le signalerait.
        // TROISIÈME chemin de sortie de layout() -- le J2 en avait DEUX.
        return Halt::Stopped;
      }
      note_script_outcome(parser_->pending_script().element, o);
      scripts_executes_ = true;              // gèle maybe_restart_encoding (R7)
      parser_->resume_after_script();
      continue;                              // ne PAS retomber dans le switch
    }
    switch (parser_->pump(in)) {
      case html::ParseStatus::Done:         parse_done_ = true; break;
      case html::ParseStatus::Interrupted:  return Halt::Stopped;
      case html::ParseStatus::NeedInput:    /* inchangé */        break;
      // ⚠️ LE CORPS DU J2 DISPARAÎT D'ICI. Il appelait resume_after_script() sur
      // place ; le garder exécuterait le script DANS la même itération et
      // laisserait la branche de reprise ci-dessus SANS PRODUCTEUR.
      case html::ParseStatus::AwaitingScript: break;
    }
    maybe_restart_encoding();
  }
  return builder_.rebuild(doc_, cols, in, reports_, list_);   // <- §19.2
}

bind::ScriptOutcome HtmlPage::lancer_ou_reprendre(Interrupt& in) {
  if (!js_) {
    // ⚠️ CONSTRUIT À LA PREMIÈRE SUSPENSION : une page sans <script> n'alloue
    // aucun état JS. Cas : web_page_html_a_page_without_script_builds_no_bindings.
    // Et c'est ICI que le DomHost membre de PageBindings naît -- LA LIGNE que le
    // dossier du J2 cherche depuis sa clôture et que son grep ne rendait pas.
    // ⚠️ CE COMMENTAIRE N'ÉCRIT PAS LA FORME D'INITIALISATION DU MEMBRE : la
    // première rédaction l'écrivait, et la commande n° 4 du §25.3 aurait été
    // déclarée verte SUR CE COMMENTAIRE.
    // ⚠️ LA LAMBDA PASSE PAR `parser_` (LE std::optional), JAMAIS PAR UNE
    // RÉFÉRENCE SUR L'OBJET : restart_with() fait parser_.emplace(...), et une
    // référence capturée pendrait après le premier redémarrage d'encodage --
    // un document.write dans un analyseur détruit, en Release, en silence.
    // ⚠️ `runtime_.window_heap()` rend un `bind::WindowHeap&` -- un type de
    // web/bind, que web/engine A le droit de nommer. Jamais un js::Heap&.
    js_.emplace(runtime_.window_heap(), doc_,
                [this](std::string_view s) { return parser_->document_write(s); });
  }
  if (!js_->ready()) {
    // §10.4 bis : le tas de la fenêtre était plein même après collecte. Une
    // rangée nommée, jamais un global nul déréférencé.
    return {bind::ScriptOutcome::Kind::Aborted, "tas de la fenêtre plein"};
  }
  const html::PendingScript& ps = parser_->pending_script();
  return js_->script_in_flight() ? js_->continue_script(in)
                                 : js_->run_script(ps.text, ps.src, ps.element, in);
}
```

### 14.3 Les SEPT règles de réentrance

**R1 — `pump()` n'est JAMAIS réentrée, et le J3 n'élargit pas la fenêtre d'un octet.**
Vérifié : `in_pump_` (RAII) et `insertion_points_` non vide ne sont vrais **ensemble** qu'entre
`in_.push_insertion_point();` et `return ParseStatus::AwaitingScript;` — **une seule
instruction**, dont le déroulement détruit la marque. **Le J3 n'ajoute AUCUNE ligne dans
`pump()`**, et le seul site d'appel de `run_script`/`continue_script` vit dans
`HtmlPage::layout()`, hors de la boucle du tokeniseur.

⚠️ **La conception INVERSE — appeler le script depuis `case Action::RunScript`, ce qui est le
réflexe parce que le `PendingScript` y est sous la main — élargirait cette fenêtre à la durée
entière du script.** Alors **CHAQUE** `document.write` rendrait `NoInsertionPoint`, que `DomHost`
traite (à raison : « `NoInsertionPoint` N'EST PAS UNE ERREUR ») comme un **non-échec** : le script
se termine proprement, l'arbre est valide, rien n'est journalisé, et **la moitié de la page a
disparu**. C'est la version J3 du « rendu faux qui se lit sans se remarquer », et **c'est le
risque n° 1 du jalon**.

⚠️ **Et l'assertion qui discrimine n'est PAS `reentry_refusals_for_tests() == 0`** : ce compteur
compte des **pompes** pendant une suspension, pas des écritures refusées, et il resterait à zéro
même si le script tournait dans `pump()`. **L'assertion qui discrimine est que le `<b>` écrit est
DANS L'ARBRE.** Cas : `web_page_html_a_script_that_writes_lands_in_the_tree`.
⚠️ L'en-tête de `tests/test_web_reentrance.cpp` porte une **déviation déclarée** (« HtmlPage::
layout() REPREND le script LUI-MÊME ») qui **doit être réécrite** : au J3, la porte d'entrée
devient la vraie.

**R2 — Le pont ne PEUT PAS piloter l'analyseur, et c'est STRUCTUREL.** Arête interdite neuve
`("web/bind", "web/html")` **plus** `EN_TETES[("web/bind","web/engine")] = {interrupt.hpp}`.
⚠️ **La paire seule ne suffit pas** : `bind` a besoin d'`Interrupt&`, donc l'arête
`("web/bind","web/engine")` existera, et sans entrée dans `EN_TETES` un
`#include "web/engine/html_page.hpp"` amènerait `web/html/parser.hpp` (vérifié : `html_page.hpp`
l'inclut) et **`HtmlParser` deviendrait un type complet dans `web/bind`**, en contournant la seule
arête ajoutée. **Les deux lignes vont ensemble ou aucune.**

**R3 — Un seul pilote.** `HtmlPage::layout()` est le seul appelant de `pump`, `append`, `close`,
`resume_after_script`, `run_script` et `continue_script`. Vérifiable :
`grep -rn "js_->run_script\|js_->continue_script" src/` → exactement **deux** lignes, toutes deux
dans `html_page.cpp`, **hors du `switch`**.

**R4 — Un script, un `resume_after_script()`, et pas un de plus.** Un `resume` de trop dépile le
point d'insertion du script **englobant** ; un `resume` de moins **gèle le document**. Il vit sur
le chemin de sortie unique de la branche, après `note_script_outcome()`, et **il n'est PAS appelé
sur `Interrupted`** — le seul cas où l'analyse ne reprend pas.

**R5 — La machine n'est jamais réentrée, ET JE N'ÉCRIS PAS DE GARDE POUR ÇA.** Aucun verbe d'hôte
ne rappelle la machine au J3 : pas d'événements (décision 5), pas de rappels d'hôte, aucun
accesseur JS sur un objet hôte, et la coercition passe par `Step::Pushed` au lieu de récurser. Une
garde de réentrance sur `Vm::dispatch()` n'aurait **aucun producteur**, et le précédent du dépôt
est explicite : *« une garde que rien ne discrimine se DÉCLARE, elle ne s'écrit pas »*. **Le jour
où un gestionnaire d'événement existera (J7), c'est ICI qu'elle s'écrira, avec son producteur, et
ce paragraphe doit être retiré ce jour-là.**

En revanche **le refus de `run_script` pendant une suspension s'écrit** :
`if (in_flight_) { ++runs_refuses_; return {Kind::Aborted, "…"}; }` — il a un producteur réel (un
bogue de `HtmlPage`), et le **frère exact** chez `HtmlParser::pump()` a fait ses preuves : il
transforme un gel silencieux en compteur observable.

**R6 — `document.write` imbriqué N'EXISTE PAS au J3, et il faut le dire.** Un `<script>` **écrit**
par `document.write` n'est pas exécuté pendant l'écriture : ses octets entrent dans le tampon, et
il ne s'exécutera qu'après `resume_after_script()`, quand `pump()` l'atteindra, avec un point
d'insertion **neuf**. **La profondeur d'`insertion_points_` ne dépasse donc JAMAIS 1 au J3.** La
pile reste la bonne structure (le WHATWG l'exige, elle coûte un `vector` vide), mais **l'argument
du J2 pour une PILE plutôt qu'une case reste SANS PRODUCTEUR après le J3.** ⚠️ **Ne pas écrire
dans un rapport de tâche que le J3 « exerce la pile » : il exerce une pile de hauteur 1.**

**R7 — Un script qui a tourné GÈLE le redémarrage d'encodage.** `maybe_restart_encoding()` gagne
`if (restarted_ || scripts_executes_) return;`. **Vérifié nécessaire** : `clear_children()` passe
par `remove()`, qui **détache sans incrémenter `gen`** — donc les enveloppes du pont restent
**VALIDES** et pointent un arbre détaché ; `x.appendChild(y)` muterait silencieusement un
sous-arbre que personne ne peint, et le même script serait **ré-exécuté** sur une `js::Vm` dont
les globales sont intactes (donc un `if (!window.fait) { window.fait = 1; document.write(…) }` —
le motif le plus courant d'un script à écriture — **ne s'exécuterait jamais la seconde fois**, et
son contenu disparaîtrait). C'est le frère exact du `builder_ = paint::ReadingModeBuilder{}` que
le J2 a dû ajouter dans `restart_with()`, pour la raison écrite sur place : *un état de reprise
qui survit à la disparition de son sujet*. Un redémarrage **avant** le premier script reste
licite, et `restart_with()` doit alors **détruire `js_`** (objet global neuf : les globales d'un
document jeté ne survivent pas).

⚠️ **La forme `if (js_ && js_->script_in_flight()) js_->abandon();` en tête de
`maybe_restart_encoding()` est INATTEIGNABLE** avec cette boucle : `Interrupted` fait
`return Halt::Stopped` **avant** la fin du corps, et la branche de reprise fait `continue`. C'est,
par la doctrine du dépôt, une garde que rien ne discrimine. **`scripts_executes_` est la bonne
forme.**

---

## 15. L'interruption

### 15.1 ⚠️ D'abord, une correction de la décision 2 telle qu'elle est FORMULÉE

La décision 2 dit « l'interruption a UN SEUL point de consultation dans la boucle de
répartition ». **C'est vrai de l'EXÉCUTION et faux du MODULE**, et le laisser passer reproduirait
**mot pour mot** la faute que `interrupt.hpp` a déjà corrigée sur lui-même : *« ce commentaire
disait "après chaque ligne logique repliée" : c'était vrai de `layout()` elle-même, et faux du
fichier entier »*.

**Il y a SIX boucles longues dans `web/js` + `web/bind` — la première rédaction en comptait cinq et
oubliait le codec de frontière. La liste est close, et chacune porte son
poll — sauf une, délibérément :**

| # | Boucle | Grain | Pourquoi elle ne peut pas être omise |
|---|---|---|---|
| 1 | `Vm::dispatch()` | **une instruction** | le point de sûreté, §9.2 |
| 2 | `Lexer::jeton_suivant()` / `AstParser` | un jeton / un nœud | **sans ça, un script minifié de 1 Mio est UN SEUL appel sans une consultation** : le moteur cesse de répondre pendant toute la compilation. C'est le défaut que `kFeedSlice` ferme côté HTML, réintroduit par la porte neuve |
| 3 | Les natifs qui bouclent (`String.prototype.{indexOf, toUpperCase, trim}`, `split` à séparateur chaîne, le sérialiseur de chaîne de `JSON.stringify`, la concaténation de `Add`) | par élément / par bloc | la signature le rend **structurel** : `Interrupt&` est dans tous les natifs (§12.1) |
| 4 | **La machine de motifs** (`RegexProgram` : compilation ET appariement) | un pas de retour arrière | §11.4. C'est la boucle la plus susceptible de tourner longtemps sur une entrée hostile courte |
| 5 | `Heap::collect_garbage()` | **AUCUN, ET C'EST DÉLIBÉRÉ** | interrompre un marquage à mi-chemin laisse `marked` incohérent ; reprendre exigerait un GC incrémental avec barrières d'écriture, c'est-à-dire un autre moteur. **C'est la seule section vraiment ininterruptible de `web/js`**, bornée par le nombre de cellules vivantes. ⚠️ **À MESURER** contre le budget de 100 ms du §14.3 du maître |
| 6 | **Le codec de frontière** (`to_utf8` / `to_utf16`, §13.5) | **AUCUN, ET C'EST DÉLIBÉRÉ — à mesurer** | O(n), traversé à chaque appel du pont : `document.body.textContent` (jusqu'à `kMaxTextContentBytes` = 8 Mio) et `document.write(s)` (jusqu'à `Str::kMaxLength`, soit 24 Mio d'UTF-8 produits) en **un** appel. Pourquoi pas un `Interrupt&` : un arrêt au milieu d'un appel au pont exigerait un **septième** `ForeignStatus`, et casserait le miroir exact de `HostStatus` que le `switch` du §13.2 garantit. Une passe linéaire de 24 Mio se mesure en dizaines de millisecondes ; **elle est mesurée contre le budget de 100 ms** (§16.3), et si elle le dépasse, le remède est déjà nommé : convertir **avant** l'appel d'hôte, au répartiteur, avec abandon-et-rejeu — sûr pour la même raison qu'au §11.5, puisque rien n'a encore muté |

**Le grain retenu pour le point de sûreté est UNE INSTRUCTION**, et `Interrupt` porte **déjà** la
raréfaction : `interrupt.cpp` fait `if (++ops_ < kPollInterval) return;` avec
`kPollInterval = 256`. Un budget local de 256 opcodes **par-dessus** donnerait une consultation
réelle tous les 65 536 opcodes — trop. C'est le même choix que `Tokenizer::next()` (« `Interrupt`
EST CONSULTÉE UNE FOIS PAR OCTET CONSOMMÉ, EN UN SEUL ENDROIT »), pour la même raison, et il
enlève un paramètre qui n'aurait servi qu'à se tromper.

### 15.2 Les instructions qui peuvent être longues — liste close, chacune bornée

| Chemin | Coût réel | Borne posée par le J3 |
|---|---|---|
| `Add` sur deux chaînes | O(len) — `s = s + s` atteint des Mio en vingt tours | `Str::kMaxLength` → `RangeError`. **NON MESURÉE** |
| `host_get("textContent")` → `collect_text()` | parcourt **tout le sous-arbre**, jusqu'à `kMaxNodes` = 2²⁰, **sans consulter aucune `Interrupt`** — et son propre commentaire dit qu'il devient vivant au J3 | **`kMaxTextContentBytes` = 8 Mio**, dépassement → `Throws`. ⚠️ **Une borne sur l'ENTRÉE, PAS un `Interrupt&` de plus** : ajouter le paramètre changerait les cinq virtuelles, donc la surface d'O5, donc deux fichiers de test — et le maître dit que si la réécriture touche `HostObject`, c'est que la couture était mauvaise |
| `set_property("textContent")` sur Element | détruit les enfants **directs** | `kMaxNodes` |
| `insert_before()` → `touch()` | **O(profondeur) par insertion** | §17.3 — c'est le quadratique du J2 qui revient par la porte neuve |
| `document.write` → `insert_at()` | O(queue non consommée) par écriture | §22, risque n° 8 — c'est le quadratique **du J3** |
| appariement d'un motif | jusqu'à exponentiel | §11.4 |
| `compile()` | bornée **à l'entrée** par `kMaxScriptBytes` | refus nommé au-delà |
| `delete a[i]` sur la partie dense → `Arr::remove_index()` | O(longueur de la queue) : chaque élément au-delà de i est re-clé en propriété (une clé décimale fabriquée par élément), **en une instruction** | `Obj::kMaxOwnProperties` → `RangeError` ; le plafond du tas → une collecte et un rejeu (rien n'est écrit avant la première copie), puis `Abort(Heap)`. **NON MESURÉE**. Exception nommée au §9.2 |
| `Object.freeze`/`seal` d'un tableau → `Arr::despecialiser()` (tâche 11c) | O(partie dense) : chaque élément dense est re-clé en propriété (une clé décimale fabriquée par élément), puis O(propriétés propres) pour les drapeaux, **en une instruction** | le plafond du tas, ou `Obj::kMaxOwnProperties` dépassé → une collecte et un rejeu (rien n'est écrit avant la première copie : R6), puis `Abort(Heap)`. **NON MESURÉE**. Exception nommée au §9.2 |
| `ForInPrepare` (le reliquat) | O(propriétés **propres** de chaque maillon de la chaîne) + O(partie dense d'un tableau-**prototype**) ; l'ensemble de dédoublonnage est **chargé** au tas pour la durée de l'instruction | le plafond du tas → une collecte et un rejeu (la pile n'est écrite qu'à la fin), puis `Abort(Heap)`. La partie dense de l'objet parcouru (tableau ou chaîne) n'y est **plus** : `ForInNext` la fabrique à la demande, un indice par instruction (revue finale, I4). Exception nommée au §9.2 |

### 15.3 Dans quel état le DOM est laissé quand un script est interrompu

**Réponse courte : dans un PRÉFIXE exact de ses mutations, toujours dans un arbre légal, jamais
rejoué.** En détail — six points, dont aucun n'est confortable, et c'est normal :

**(a) L'arbre est TOUJOURS bien formé, jamais à moitié recousu.** Le point de sûreté mord **entre
deux instructions de bytecode**, donc entre deux appels d'hôte **complets**. `DomHost` construit
**une `Mutation` par appel** : un verbe est atomique vis-à-vis de l'arbre, il n'y a pas de
transaction ouverte à laisser en plan. Et `Document` n'a **aucune méthode publique non-const** :
rien d'autre que `Mutation` ne peut avoir laissé l'arbre à moitié cousu. **Ce n'est pas de la
chance : c'est parce qu'`Interrupt` n'entre pas dans `web/dom`.**

**(b) IL N'Y A PAS DE RETOUR EN ARRIÈRE, ET IL NE PEUT PAS Y EN AVOIR.** Les mutations déjà
appliquées restent. `Mutation` n'a aucun journal, et lui en donner un voudrait dire un verbe
d'annulation, donc une **seconde porte d'écriture**, donc la fin de la promesse « il n'existe pas
d'autre porte à oublier de brancher ». Un script coupé après 3 `appendChild` sur 10 en laisse 3.
Ce qui est laissé de travers, ce sont les invariants du **SCRIPT**, jamais ceux du DOM. **C'est
acceptable UNIQUEMENT parce que le script reprend.**

**(c) LA MACHINE SURVIT, ET C'EST CE QUI ÉVITE LE PIRE.** `run_script` rend `Interrupted`,
`HtmlPage` **n'appelle PAS `resume_after_script()`** et rend `Halt::Stopped`. `suspended_` reste
vrai, le point d'insertion reste poussé, les trames et le tas restent intacts. La passe suivante
voit `script_in_flight()` et appelle `continue_script(in)`, qui reprend **à l'instruction
exacte**. Ça se branche **sans toucher** à la boucle de `RendererCore`, qui fait déjà exactement
ce qu'il faut.

⚠️ **Rejouer le script depuis le début serait le défaut le plus cher de tout le jalon** : les 3
`appendChild` déjà faits deviendraient 6, la page serait fausse, **et rien — pas un test, pas un
sanitizer, pas un utilisateur — ne le signalerait**. C'est la justification opérationnelle de la
décision 2 : sans pile explicite, la reprise exigerait de rendre la main depuis le milieu d'une
récursion C++, ce qui ne se fait pas. Cas :
`web_page_html_an_interrupted_script_resumes_it_does_not_replay_it` — compte de nœuds après deux
passes **égal** à celui d'une passe non interrompue.

**(d) LE TAMPON D'ENTRÉE AUSSI EST PARTIEL, et il ne faut SURTOUT pas reprendre l'analyse.** Un
script qui fait `write("<b>"); write("x"); write("</b>")` et qui est coupé après le deuxième
laisse `<b>x` dans le tampon. Si `layout()` appelait `resume_after_script()` là, le tokeniseur
consommerait un `<b>` non fermé, la règle EOF le refermerait, et l'arbre serait silencieusement
différent de celui que le script voulait.

⚠️ **NOUVEAU AU J3, ET À ASSERTER PLUTÔT QU'À SUPPOSER : le point d'insertion survit au RETOUR de
`layout()`.** Au J2, aucun point d'insertion ne vivait entre deux appels. L'invariant `ip >= pos_`
reste vrai (rien ne consomme, rien n'appende : les branches `NeedInput` et « script en cours »
s'excluent), mais **c'est une propriété à asserter dans un cas**, pas à supposer.

**(e) Si l'utilisateur a appuyé sur « Arrêter »**, `Interrupt::stopped()` reste vrai jusqu'à
`reset()` : la passe suivante rend `Stopped` immédiatement, le script n'est jamais repris, la page
reste telle quelle — bien formée, incomplète, **sans rangée d'erreur** (le script n'a pas échoué,
on l'a arrêté). C'est déjà la sémantique du J2 pour une analyse arrêtée. **JAMAIS de tuerie
automatique.**

**(f) Si l'interruption mène à une navigation**, `Page` est détruite, donc `PageBindings`, donc
`Vm`, donc `Document` : l'état partiel disparaît sans conséquence. ⚠️ **`~PageBindings()` doit
appeler `remove_root_source()` et `remove_weak_holder()` sur le `Heap` DE LA FENÊTRE, qui lui
survit** — l'oublier laisse le tas tracer un pont détruit à la collecte suivante.

---

## 16. Les bornes, et le protocole de mesure

### 16.1 Quatorze constantes NON MESURÉES, déclarées telles

La première rédaction en annonçait « neuf » : elle comptait des **lignes de tableau** (`kSoftBytes`
et `kHardBytes` sur une seule), et oubliait trois constantes qu'elle posait ailleurs avec leur
valeur. La revue en a ajouté une (`kMaxPatternBytes`, §11.3). Le compte, refait constante par
constante :

| Constante | Valeur proposée | Ce qu'elle borne |
|---|---|---|
| `Vm::kMaxSteps` | 200 000 000 | l'exécution d'**un** script |
| `Vm::kMaxStack` | 64 Ki cases | la pile d'opérandes |
| `Heap::kSoftBytes` | 32 Mio | le déclenchement d'une collecte, tas de la **fenêtre** |
| `Heap::kHardBytes` | 64 Mio | le plafond du tas de la **fenêtre** |
| `Str::kMaxLength` | 8 Mi unités | une chaîne |
| `PageBindings::kMaxScriptBytes` | 1 Mio | un `<script>` |
| `js::kMaxNestingDepth` | 256 | la récursion de l'analyseur de script, la profondeur JSON, **et** l'imbrication d'un motif |
| `js::kMaxPatternBytes` | 64 Ki unités | la source d'un motif, y compris construit à l'exécution |
| `js::kMaxBacktrackSteps` | à fixer | un appariement de motif |
| `dom::kMaxTextContentBytes` | 8 Mio | `collect_text()` |
| `Document::kMaxDepth` | 512 | la profondeur d'insertion par `Mutation` (§17.3) |
| `PageBindings::kMaxLogLines` | 256 | l'anneau de `console` |
| `PageBindings::kMaxLogLineBytes` | 4 096 | une ligne de `console` |
| `ScriptReport::kMaxMessageBytes` | 512 | une rangée de diagnostic |
| — | — | (et `Interrupt::kPollInterval` = 256, **existant**, mesuré au J2, hors du compte) |

**Quatorze**, comptées une par une ; c'est ce chiffre que les §21, §24.7 et §28 reprennent.

⚠️ **AUCUNE NE SE CITE COMME UN FAIT AVANT SON RELEVÉ.** C'est la leçon écrite du J2 : le premier
relevé de `kMaxFileBytes` avait gravé « 230,0 ms » comme un fait alors que c'était du bruit, et
`kFeedSlice` a mesuré **40 % d'écart** sur le même couple à dix minutes d'intervalle.

### 16.2 Le protocole, repris de `kMaxFileBytes` sans changement

**Dix passes. Minimum ET maximum rapportés SÉPARÉMENT, jamais une moyenne seule. La règle de choix
est écrite AVANT de regarder les chiffres. `/proc/loadavg` est relevé et consigné** — moins de 3×
de marge sur un délai invalide la mesure, et un implémenteur du J2 a eu un faux échec en
construisant pendant sa suite.

### 16.3 ⚠️ Quatre mesures, et QUAND chacune peut être faite

La première rédaction titrait « trois mesures à faire **avant** que le plan ne se fige », ce qui
était **insatisfaisable** pour l'une d'elles (la pause du ramasse-miettes ne se mesure pas avant
que le tas existe), et le §25.2 les rangeait toutes en dernier. Chacune a désormais son moment :

| # | Mesure | Faisable | Où elle est rangée |
|---|---|---|---|
| 1 | **Le quadratique de `document.write`** | **aujourd'hui**, sur le seul J2 : `InputStream::write_at_insertion_point()` existe (`input_stream.hpp:118`) | **avant l'écriture du plan**, et son chiffre entre au plan |
| 2 | **Le coût de `for (k in noeud)`** — `property_names()` et `method_names()` rendent un `std::vector<std::string>` **par valeur** | **aujourd'hui**, sur `DomHost` (`host.cpp:83`) | **avant l'écriture du plan** |
| 3 | **La pause de `Heap::collect_garbage()`** contre le budget de 100 ms | à la livraison du tas | **tâche 3**, à côté du mode torture |
| 4 | **Le codec de frontière** sur 24 Mio contre le même budget (§15.1, boucle n° 6) | à la livraison du pont | **tâche 18** |

Sur la mesure n° 1, ce qu'elle doit savoir qu'elle mesure : `insert_at()` coûte O(queue non
consommée) par écriture, et `for (i=0;i<10000;i++) document.write("x")` sur une queue de 8 Mio fait
80 Gio de `memmove`. ⚠️ **`kMaxWrittenBytes` borne la SOMME des tailles écrites, jamais le produit
écritures × queue : il ne borne rien ici.** ⚠️ **Ce qui sauve le J3 est un ACCIDENT** :
`HtmlPage::kFeedSlice` = 512 garde la queue minuscule. **Au J5a, avec des tronçons réseau,
l'accident disparaît.** À dire dans le protocole, sinon la mesure passera à côté de ce qu'elle croit
mesurer. Mesurer sur des queues de 1, 4 et 8 Mio. *Mitigation si la mesure est mauvaise : un tampon
d'insertion différé dans `InputStream`, vidé paresseusement au prochain `next()`/`peek()` —
légitime précisément parce que rien ne consomme entre le `push` et le `pop`.*

Sur la mesure n° 2 : le J4 tranchera **sur un chiffre**, pas sur une intuition (§21).

### 16.4 ✅ Les mesures d'avant le plan — FAITES le 6 septembre 2026

Banc hors dépôt lié à `build-release/libsshos_core.a` (`-O2`), dix passes, minimum et maximum
séparés ; `/proc/loadavg` 0,87 avant, 1,97 après.

**Mesure n° 1 — 10 000 `write_at_insertion_point("x")` derrière une queue non consommée de T octets :**

| T | min | max |
|---|---|---|
| 512 o (`kFeedSlice`, le cas réel du J3) | 0,31 ms | 0,40 ms |
| 64 Kio | 36,4 ms | 50,3 ms |
| 1 Mio | 866 ms | 1 311 ms |
| 4 Mio | 3 074 ms | 4 522 ms |
| 8 Mio | 7 402 ms | 9 655 ms |

**Le quadratique est réel, et l'accident qui sauve le J3 aussi** : à 512 octets de queue, il est
invisible. **Décision : aucune mitigation au J3** — le tampon d'insertion différé est du J5a, avec
le producteur qui supprime l'accident. **Mais l'accident est GARDÉ** : un cas,
`web_page_html_the_unconsumed_tail_at_a_script_is_at_most_a_feed_slice`, asserte qu'au moment
d'une suspension sur `<script>` la queue non consommée ne dépasse pas **3 × `kFeedSlice`** —
l'analyseur ne reçoit une tranche que sur `NeedInput`, donc après avoir tout consommé
(`html_page.cpp:49, 66-78`), mais la tranche est **décodée** avant d'entrer, et un octet
windows-1252 devient jusqu'à trois octets UTF-8 (`€`, U+20AC). Le jour où le
J5a changera l'alimentation, ce cas rougira **avant** que la page ne mette neuf secondes.

**Mesure n° 2 — un tour de `for (k in element)`** (`property_names()` + `method_names()`) : **199 à
331 ns, 2 allocations**. Négligeable à l'échelle d'un élément du J3 ; le chiffre est consigné
pour que le J4 rejuge avec ~300 propriétés de style plutôt que sur une intuition.

**Mesure n° 3 — la pause de `collect_garbage()` sur un tas plein de vivants** (tâche 3 de la phase A,
Release `-O2`, dix passes, minimum et maximum séparés). Trois tas : de GROSSES cellules (objets
d'environ 336 octets, jusqu'à `kSoftBytes`), de PETITES cellules (chaînes de 1 à 4 unités tenues par
un tableau) jusqu'à `kSoftBytes`, puis les mêmes jusqu'à ce que le tas refuse (voir plus bas
l'octet près). Quatre séries (minimum / maximum, en ms ; `/proc/loadavg` de 0,9 à 1,9) :

| tas | série 1 | série 2 | série 3 | série 4 |
|---|---|---|---|---|
| grosses cellules, 99 865 cellules | 13,3 / 14,7 | 10,4 / 16,1 | 10,2 / 18,1 | 11,4 / 24,6 |
| petites, mou, 524 290 cellules | 14,0 / 43,5 | 14,3 / 29,2 | 12,4 / 24,1 | 15,5 / 34,2 |
| petites, plafond dur, 1 048 578 cellules | 26,6 / 123,2 | 33,6 / 90,9 | 29,5 / 48,2 | 26,3 / 87,5 |

Série 5 (la seule qui imprime les octets comptés ; charge 0,94 avant, 1,03 après) :

```
BANC gc petites cellules, mou : 524290 cellules vivantes, 36176018 octets comptes (plafond dur 67108864), pause min 13.6 ms max 43.2 ms (budget 100 ms)
BANC gc petites cellules, plafond dur : 1048578 cellules vivantes, 55574674 octets comptes (plafond dur 67108864), pause min 24.7 ms max 51.1 ms (budget 100 ms)
```

**Ce que les chiffres portent.** Le remplissage « jusqu'au plafond » s'arrête à 53,0 Mio comptés
(55 574 674 octets) sur 64 Mio (le doublement du vecteur dense du tableau est refusé avant) : ce n'est pas le plafond
atteint à l'octet. Le maximum le plus long mesuré est **123,2 ms, au-dessus du budget de 100 ms**
du §14.3 du maître, sur le tas le plus peuplé et le plus lourd ; il **rouvre la question du
ramasse-miettes incrémental mono-fil du §21** pour un tas proche du plafond. Sous `kSoftBytes`
(où la collecte se déclenche normalement), le maximum mesuré est de 43,5 ms. **Le minimum est le
moins dispersé d'une série à l'autre, sans être stable** (26,3 à 33,6 ms au plafond, soit ±12 % ;
le maximum, lui, varie du simple au double — 48,2 à 123,2 ms au plafond — et celui du tas de
grosses cellules est passé de 9,7 à 14,7 ms sur le même code selon la charge de la machine). Ces mesures **ne
séparent pas l'effet du nombre de cellules de celui des octets** : à octets égaux (32 Mio), cinq
fois plus de cellules donne un minimum voisin (13,3 contre 14,0 ms). **L'exécution en Debug
(ASan) est une seule passe, sans le tas poussé au plafond, et n'est pas une mesure** ; sa ligne
porte « Debug, 1 passe, non comparable ».

---

## 17. Les défauts du J2 que le J3 rend ATTEIGNABLES — à corriger DANS le jalon

Ce ne sont pas des orphelines. Ce sont des **défauts**, éteints au J2 faute de script, et que le
premier script réveille. Les corriger appartient à ce jalon : les laisser serait livrer un moteur
qui casse la page qu'il vient d'apprendre à modifier.

### 17.1 ⚠️ La revalidation : UN prédicat, la LIAISON, posé aux deux moitiés

`revalidate_open_elements()` est aujourd'hui
`while (!open_.empty() && !mut_.alive(open_.back().id)) open_.pop_back();` : elle dépile les
poignées mortes **depuis le sommet** et s'arrête au premier vivant. Son commentaire (corrigé le
1ᵉʳ septembre, `tree_builder.cpp:132-158`) le dit lui-même : « la pile conserve une poignée morte
EN SON MILIEU », et « AUCUN DES DEUX VERBES NE TUE UN SOUS-ARBRE ». Le J3 donne un producteur à
chacun des trous qu'il déclare.

**Le prédicat retenu pour TOUT ce qui suit n'est pas la VIE, c'est la LIAISON** : un nœud est lié
quand la chaîne de ses parents atteint `root_`. La vie ne couvre qu'une des trois façons de perdre
un nœud ; la liaison couvre les trois — **détruit** (`textContent =`), **détaché** (`removeChild`),
et **déplacé** (`insertBefore`, qui est un déplacement). Elle exige **un second lecteur sur
`Mutation`, `parent_of(NodeId)`**, frère exact d'`alive()`, qui existe déjà pour la même raison :
`TreeBuilder` ne tient qu'une `Mutation`, pas un `Document`.

⚠️ **La première rédaction posait la liaison à la moitié 1 et réutilisait `alive()` à la moitié 2**
— le prédicat que la moitié 1 venait de rejeter. Le défaut que ça laissait est le plus grave du
paragraphe (§17.1, moitié 2, plus bas).

**Moitié 1 — la pile `open_`.** Producteur :

```html
<div><span><script>
  var d = document.body.firstChild;   // <div>, ouvert, AU MILIEU de open_
  d.parentNode.textContent = "";      // détruit <div> ; <span> et <script> survivent
  document.write("<b>x</b>");
</script></span></div>
```

Correctif : **couper `open_` au premier `i` dont le parent n'est pas celui que l'insertion lui a
donné.** ⚠️ **Et ce parent n'est PAS toujours `open_[i-1]`** — la première rédaction écrivait
« `open_` est un chemin dans l'arbre par construction », et c'est **faux au-delà du plafond** :
`point_d_insertion()` (`tree_builder.cpp:71-74`) rend `open_[kMaxProfondeur - 1]` dès que la pile
dépasse 256, donc **tous** les éléments d'indice ≥ 256 sont enfants de `open_[255]`. Écrit contre
`current()`, le prédicat amputerait `open_` de tout ce qui dépasse 257 entrées sur une page
profonde et scriptée — et le commentaire de `point_d_insertion()` nomme ce dégât en toutes
lettres : « tronquer la pile ferait correspondre un `</b>` excédentaire à un `<b>` ANTÉRIEUR et
dépilerait à travers lui, ce qui déplacerait du contenu ». Le prédicat s'écrit donc **contre la
règle de `point_d_insertion()`** :

> `parent_attendu(i) = (i == 0) ? root_ : open_[min(i, kMaxProfondeur) - 1].id`
> — couper `open_` au premier `i` tel que `parent_of(open_[i].id) != parent_attendu(i)`.

⚠️ **Un correctif limité à « balayer toute la pile et compacter les morts » NE SUFFIT PAS** : sur
`removeChild` d'un élément ouvert, les entrées sont **vivantes**, `insert_before` **réussit** sous
un parent détaché, et le contenu écrit **plus tout le reste du document** devient injoignable
depuis `doc.body()`. Aucune assertion sur `open_.size()` ou `alive()` ne discrimine ce défaut.

**Moitié 2 — les poignées EN CACHE hors de `open_`, et c'est le trou le plus profond.**
`NodeId::valid()` est `gen != 0` : il reste vrai sur une poignée morte **et** sur une poignée
détachée. `TreeBuilder` garde **quatre** poignées hors de `open_` — **`html_`**, `head_`, `body_`,
`text_run_` (`tree_builder.hpp:209, 225`) — plus le drapeau `body_open_`, et les teste avec
`.valid()` (`ensure_html()` : `tree_builder.cpp:80`). `insert_before()` refuse un parent **mort**
mais ne contrôle **jamais** l'attachement du parent, et les `(void)` jettent les refus.

Deux pages qui cassent, toutes deux atteignables dès le premier script, **sans aucun verbe neuf** :

```html
<head><script>document.firstChild.textContent="";document.write("<title>Hi</title>")</script>
```

`<head>` détruit ; `ensure_head()` voit `head_.valid()` vrai, la **rempile** et la rend comme
parent ; `insert_before` refuse ; le `(void)` avale. **Le `<title>` écrit disparaît, l'arbre reste
valide, `Document::title()` ne rend rien.**

```html
<body><script>document.removeChild(document.firstChild);document.write("<p>x")</script>
```

⚠️ **La première rédaction déclarait « `html_` est sauf : la racine refuse `textContent` et
`destroy()` refuse la racine ». C'était vrai de la DESTRUCTION, faux du DÉTACHEMENT.**
`removeChild` est annoncé sur un `Document` depuis le J2 (`host.cpp:94`), `Mutation::remove()`
détache **sans toucher `gen`**, `<html>` reste `alive()` **et** `.valid()`, `ensure_html()` et
`ensure_body()` le rempilent, `insert_before()` réussit sous un parent détaché, `Document::body()`
descend depuis `root_` et rend `kNullNode`, `block_owners()` sort. **Page entièrement vide — sans
exception, sans rangée, sans journal.** Et une revalidation par `alive()` le manquait **en
entier**.

**Correctif — un seul, homogène, à sa vraie place.** Dans **`TreeBuilder::revalidate_open_elements()`**
— publique, déjà appelée par `HtmlParser::resume_after_script()` (`parser.cpp:119`), qui reste
**inchangée**. (La première rédaction plaçait ce code dans `resume_after_script()`, méthode
d'`HtmlParser`, où `head_`, `body_` et `mut_` sont des **privés de `TreeBuilder`** : il ne
compilait pas là, et le réflexe aurait été d'ouvrir des accesseurs publics.) Après la troncature
de `open_` :

```cpp
// LE MÊME PRÉDICAT QU'À open_ : LA LIAISON, PAS LA VIE.
for (dom::NodeId* h : {&html_, &head_, &body_}) {
  if (!lie(*h)) *h = dom::kNullNode;            // lie() : parent_of jusqu'à root_
}
if (body_ == dom::kNullNode) body_open_ = false;
text_run_ = dom::kNullNode;                     // toujours : un script a pu écrire au milieu
```

et `ensure_html`/`ensure_head`/`ensure_body`/`append_char` testent `!= kNullNode` sur une poignée
que cette passe garantit liée. Coût : O(profondeur) par poignée, trois poignées, **une fois par
script** — pas par jeton.

**Cas discriminants** — aucun n'asserte `open_.size()` ni `alive()`, ils assertent le **RÉSULTAT** :

1. après le premier script ci-dessus, le `<title>` écrit est atteignable depuis `doc.head()` et
   `Document::title()` le rend ;
2. après le second, le `<p>` écrit est atteignable depuis `doc.body()` ;
3. **un document de 300 niveaux imbriqués contenant un `<script>` inoffensif** se construit
   **exactement** comme sans le script — balises fermantes rappariées à l'identique. Frère de
   `web_html_tree_a_very_deep_document_stays_under_the_depth_ceiling` (`test_web_html.cpp:716`),
   qui construit déjà 3 000 `<b>` imbriqués : il suffit d'y glisser le script.

**Et faire remonter les refus.** Les `(void)mut_.insert_before(...)` sont ce qui transforme une
poignée périmée en perte silencieuse. Au minimum un compteur
`TreeBuilder::insertions_refusees_for_tests()` : sans lui, **aucun oracle ne peut jamais
distinguer « rien à insérer » de « insertion refusée »**.

### 17.2 `element_by_id()` — les deux résidus réels, et la cause que le dossier se trompe

⚠️ **Le §12 de `docs/REPRISE-NAVIGATEUR.md` écrit « la table garde une poignée morte et `alive()`
la rejette ». C'est FAUX** : `Mutation::destroy()` boucle sur les attributs et appelle
`forget_id()`, qui **efface** l'entrée, et `tests/test_web_dom.cpp:288-291` **gèle** ce
comportement. **Un correctif écrit contre cette cause-là ne marchera pas.**

Les deux résidus réels, tous deux atteignables au J3 :

- **(a) frère vivant, table effacée.** `<p id=x>` puis `<q id=x>` : `set_attr` fait `emplace`,
  **premier arrivé gagne**, donc `q` n'est jamais enregistré (gelé par
  `test_web_dom.cpp:174-175`). Détruire `p` **efface** l'entrée → `getElementById("x")` rend
  `null` alors que `q` est vivant et porte `id=x`. **Symptôme du §12, cause inverse.**
- **(b) élément DÉTACHÉ enregistré, et c'est le plus fort.** `document.cpp` le dit lui-même :
  *« `Mutation::set_attr()` enregistre l'`id` de N'IMPORTE QUEL élément, ATTACHÉ OU NON, et ce
  lecteur ne vérifie que `alive()`, jamais l'appartenance à l'arbre. […] ÉTEINT AU J2 ;
  atteignable au J3. »* `document.createElement('div').setAttribute('id','nav')` capture la clé
  **définitivement** — et avec la table d'enveloppeurs faible, le nœud reste vivant, hors arbre,
  injoignable, et `HtmlPage::row_of_fragment()` y défilerait.

**Correctif retenu, une seule tâche, un seul fichier : vérifier l'APPARTENANCE À L'ARBRE** dans
`element_by_id()` — une remontée jusqu'à la racine, donc O(profondeur) sur un chemin appelé une
fois par fragment, jamais par rangée. C'est **exactement** la forme que `document.cpp` réclame par
écrit, et elle ferme (b). Pour (a), la forme propre est que `forget_id()` **cherche un
successeur** parmi les éléments vivants portant l'`id`, ou que la table devienne multi-valuée.

### 17.3 ⚠️ Le quadratique de profondeur revient par la porte neuve

C'est **littéralement** la leçon du J2 : *« un correctif peut DÉPLACER un défaut : le quadratique
corrigé à la tâche 2 est réapparu à la tâche 7, mesuré PIRE qu'à l'origine »*.
`TreeBuilder::kMaxProfondeur = 256` vit dans **`web/html`** ; JavaScript écrit par `Mutation`, qui
n'a **aucune** borne de profondeur, et `touch()` remonte la chaîne d'ancêtres à chaque insertion.

Chiffres **mesurés au J2** et inscrits dans `tree_builder.hpp` : 20 000 niveaux = 200 090 012 pas
= 3 423 ms, soit n²/2. À 100 000 niveaux —
`for (var i=0;i<1e5;i++){ var d = document.createElement('div'); p.appendChild(d); p = d; }` —
c'est ~5×10⁹ pas : la page met des dizaines de secondes, la bande « Attendre / Arrêter » sort, et
**personne ne saura pourquoi**.

**Correctif : `Mutation::insert_before()` refuse au-delà de `Document::kMaxDepth = 512`.**
512 > 256, donc **aucun comportement du J2 ne bouge** (le constructeur d'arbre aplatit à 256 bien
avant), et JavaScript reçoit `Throws` à 512.

⚠️ **CE QUE CETTE GARDE NE FERME PAS, et il faut l'écrire avant que quelqu'un ne la croie
complète** : la construction **PAR LE BAS** y échappe — `neuf.appendChild(chaine_detachee)` mesure
la profondeur du **PARENT**, pas la **hauteur** de l'enfant. Borner la hauteur exigerait un champ
par créneau tenu à jour en O(profondeur), c'est-à-dire le problème qu'on essaie de fermer.
**Résidu déclaré, J4, avec la mesure à faire.**

### 17.4 Le rebouclage de `gen`

Tranché, et traité au §10.4 : le correctif de trois lignes entre au J3.

### 17.5 Le huitième chemin de sortie — `<script>` après `</html>`

`parser.cpp` documente en toutes lettres : après `</html>`, `tb_stopped_` est vrai, les jetons
n'atteignent plus le constructeur d'arbre, donc **un `<script>` placé là ne produit ni
`RunScript`, ni suspension, ni élément dans le DOM, ni même la rangée du mode lecture**. Mesuré au
J2 : `<p>a</p></html><script>alert(1)</script><p>b</p>` → 0 suspension, arbre réduit à `<p>a</p>`.
Le motif est **extrêmement courant** sur le web réel (analytique, widget de chat, pixel de suivi),
et au J3 le symptôme devient « ce site ne marche pas », **sans le moindre fil à tirer**.

**Tranché le 5 septembre : compter au J3, corriger au J5a avec le mode « after body ».** Le J3
livre, dans la branche `else` de `if (!tb_stopped_)` de `parser.cpp`, la reconnaissance d'une
balise ouvrante `script` et un compteur `HtmlParser::scripts_dropped_after_html_for_tests()`, plus
un cas qui le mesure.

⚠️ **Aucune rangée n'est émise, et c'est une conséquence du canal choisi, pas un oubli** :
`ScriptReport` est indexé par `dom::NodeId` du `<script>`, et **ici l'élément n'entre jamais dans
l'arbre**, donc il n'y a rien à indexer. L'émettre exigerait de fabriquer un nœud de synthèse dans
le DOM — visible depuis `getElementById`, `firstChild`, `textContent` — ce qui contredirait le
canal. **Un compteur maintenant, une rangée quand le mode « after body » donnera un vrai nœud.**

### 17.6 Les deux gardes non discriminées du J2 — ce que le J3 peut leur faire

`!suspended_` dans `resume_after_script()` et `in_pump_` dans `document_write()` : leur
inatteignabilité au J2 tenait à ce qu'aucun script ne tournait. **Le meilleur résultat possible du
J3 est de les rendre atteignables** — c'est-à-dire d'écrire un cas qui les franchit pour de vrai.

⚠️ **Mais ce n'est PAS un objectif à forcer.** Avec R1 et R3 tenus, `in_pump_` reste inatteignable
**par construction**, et le rendre atteignable voudrait dire casser R1. **Le rapport de tâche doit
dire laquelle des deux a été franchie et laquelle reste déclarée**, sans arrondir.

### 17.7 Les corrections de PROSE, à faire avant de s'appuyer dessus

Chacune est un commentaire ou un paragraphe **faux** qui ferait mal relire le code.

1. `tree_builder.hpp` — `PendingScript::src` : « TOUJOURS VIDE au J2 » est **faux**.
   `tree_builder.cpp` le remplit (`script_src_` est lu des attributs et copié dans `pending_`).
   Le champ **a** un écrivain ; ce qui manque est le **lecteur**, et le J3 le livre.
2. `docs/REPRISE-NAVIGATEUR.md` §12 — le mécanisme d'`element_by_id` est **faux** (§17.2).
3. `host.cpp` — la promesse « le nettoyage récursif […] est le travail du ramasse-miettes de
   web/bind, J3 » : **le J3 ne le livre pas** et la refuse comme mal posée (§10.6).
4. `docs/REPRISE-NAVIGATEUR.md` — **deux** endroits restés sur l'ancien motif de
   `revalidate_open_elements()` : la ligne du tableau du §12 (l.826) et l'entrée M11 bis du §9
   (l.412-414). ⚠️ La première rédaction visait ici le commentaire de `tree_builder.cpp` : il est
   **déjà corrigé**, depuis le 1ᵉʳ septembre (commit `43df4c4`, quatre jours avant cette spec), et
   la spec en **fabriquait** même une citation (« […] y resterait ») en soudant la tête du motif
   réfuté à la queue d'une phrase du dossier. Corrigé au §17.1.
5. `input_stream.cpp` — le paragraphe de la branche de rebasage de `compact()` promet un
   producteur « J3/J5a ». **Le J3 ne le fournit pas** (§27.1) ; la date J3 doit **tomber**, comme
   celle d'`unconsume()` est tombée au recompte du J2. *Une exigence de retrait datée d'une tâche
   qui n'a pas livré l'appelant se périme en silence.*
6. `tree_builder.hpp`, `parser.hpp`, `html_page.cpp` — les **trois** annonces de la signature
   `bind::run_script(host_, parser_.pending_script())`, qui **ne peut pas s'écrire** (§4.2).
7. `document.hpp` — le paragraphe d'`attr_names_for_tests()` annonce son lecteur « au J3 ». **Il
   est CORRIGÉ, pas retiré** : son lecteur passe au J4 avec `element.style`.

### 17.8 ⚠️ Un nœud créé par un script n'a pas d'origine dans la source — et `row_of_fragment()` le trouve en haut de page

Éteint au J2, où seul le constructeur d'arbre crée des nœuds, toujours avec une étendue réelle.
Au J3, `DomHost::call_method("createElement")` crée le nœud avec `SourceSpan{}` (`host.cpp:260`),
c'est-à-dire `{begin = 0, end = 0}`, et `set_property("textContent")` propage l'étendue de son
hôte (`host.cpp:208`). Or `HtmlPage::row_of_fragment()` rend la première rangée où
`off != kNoSource && off >= sp->begin` (`html_page.cpp:263`) — **vrai dès la première colonne
source de la première rangée** quand `begin == 0`.

**Conséquence** : un lien `#nav` vers un élément créé par script fait défiler **en haut du
document** au lieu de l'élément. La page est bien formée, le lien répond, il défile au mauvais
endroit — rendu faux qui se lit sans se remarquer. Le §17.2 ne le ferme pas : ici l'élément est
**attaché**.

**Correctif** : `row_of_fragment()` remonte au **premier ancêtre portant une étendue non nulle**,
et rend `std::nullopt` s'il n'y en a aucun. Cas, qui asserte le résultat et non le symptôme :
`<p id=a>…</p><p>…</p><script>…crée un #nav dans le second <p>…</script>` puis
`row_of_fragment("nav")` égale la rangée du second `<p>`, **pas 0**.

⚠️ **La question plus large est nommée, pas tranchée** : un nœud créé par script n'a pas d'origine
dans la source. Ça touchera la sélection et la copie du J4 (la correspondance cellule → nœud du
§17.1 du maître). C'est une dette **distincte** de `col_source` (§3.2 n° 4), qui parle d'autre
chose, et elle est inscrite au §21.

---

## 18. Herméticité — l'outil, et ses trous à fermer

### 18.1 ⚠️ La prémisse « `couches.py` laisse passer un include relatif » est PÉRIMÉE

Vérifié le 5 septembre 2026 : `refus()` porte déjà le test `".."`, et
`python3 tools/couches.py --essai` rend **rc=0** avec cinq témoins positifs, dont
`src/web/dom/faux.cpp (web/dom -> ..) via ../engine/page.hpp` et
`src/apps/browser/faux.cpp (apps/browser -> web/js) via web/js/interp.hpp`. **Ne pas reconcevoir
contre un trou déjà rebouché.**

### 18.2 Des RÈGLES, pas des paires

```python
_BIND_AUTORISE = {"web/js", "web/dom", "web/engine"}   # web/engine restreint par EN_TETES

def _js_interdit(a, b):
    """web/js n'inclut RIEN de web/ sauf les feuilles de web/engine, et n'est
    inclus QUE par web/bind. RÈGLE, pas énumération : web/css (J4) et web/http
    (J5a) sont interdits PAR DÉFAUT, jamais autorisés par oubli."""
    if a == "web/js" and b.startswith("web/") and b != "web/engine":
        return True
    return b == "web/js" and a != "web/bind"

def _bind_interdit(a, b):
    if a == "web/bind" and b.startswith("web/") and b not in _BIND_AUTORISE:
        return True
    return b == "web/bind" and a != "web/engine"

EN_TETES[("web/js",   "web/engine")] = {"web/engine/interrupt.hpp"}
EN_TETES[("web/bind", "web/engine")] = {"web/engine/interrupt.hpp"}
```

⚠️ **ET IL FAUT LES CÂBLER DANS `refus()`**, à côté de `_browser_interdit()` : un prédicat défini
et jamais appelé est un prédicat **mort**, et c'est une faute qui a déjà été commise sur cette
famille.

⚠️ **La boucle qui ferme `daemon` est une ÉNUMÉRATION de modules existants** : `web/js` et
`web/bind` n'y sont pas, et pourraient inclure `daemon/journal.hpp` sans un mot — alors que c'est
**cette interdiction** qui empêche mécaniquement `HtmlPage` de journaliser et qui force la chaîne
`take_log()` du §12.8. **À réécrire en RÈGLE** (« tout `web/*` sauf `web/renderer` »).

**La moitié INVERSE** — `web/{dom,html,paint,text} → web/{js,bind}` — est portée par la **seconde
clause** de chaque prédicat ci-dessus (`b == "web/js" and a != "web/bind"`), et **n'a besoin
d'aucune paire**. La première rédaction ajoutait huit paires sous l'en-tête « la moitié inverse
n'existe pour AUCUN module » : c'était **faux** (le précédent `web/html` ↔ `web/paint` est dans
`INTERDIT`, `couches.py:105` et `:107`) et **redondant** (les huit étaient déjà couvertes). Elles
sont retirées.

**La fermeture du hors-`web/` vers `web/`, en RÈGLE.** La première rédaction disait « `common/` est
la seule couche sans aucune règle » et la fermait par une énumération `{("common", "web/" + m) for
m in (…)}`. **Les deux sont faux** : mesuré, **onze** couches de `src/` n'ont aucune règle dans
aucun sens (`app, apps, client, common, input, main.cpp, pty, render, shell, vt, wm`), et une
énumération de modules existants est **exactement** la faute que `couches.py:85` documente comme
la sienne (« un ensemble fermé ne peut pas exprimer une règle sur un ensemble OUVERT ») — `web/css`
y serait autorisé par oubli au J4. Forme retenue :

```python
_HORS_WEB_AUTORISE = {("apps/browser", "web/wire"), ("apps/browser", "web/url"),
                      ("main.cpp", "web/renderer")}   # sans elle, --strict passe au ROUGE

def _hors_web_interdit(a, b):
    """Une couche HORS de web/ n'inclut web/ que par la liste blanche. RÈGLE :
    vaut pour common/, render/, input/ -- et pour web/css au J4, par défaut."""
    return (not a.startswith("web/")) and b.startswith("web/") \
        and (a, b) not in _HORS_WEB_AUTORISE
```

Câblée dans `refus()` comme les deux autres. ⚠️ **Réserve, mesurée** : le second saut n'existe pas
aujourd'hui — `grep -rn '#include "web/' src/render/ src/input/ src/common/` ne rend rien. Le
chemin est **autorisé**, pas **emprunté**. Et le filet transitif réel reste `-MM` (§4.7) ; ceci en
est le second, direct.

### 18.3 Quatre trous mesurés, à fermer en plus

1. ⚠️ **`web/js/../dom/host.hpp` échappe au garde `..`.** `scan()` ne retient une arête que si
   `c_de != c_vers` (`couches.py:213`) ; `couche("web/js/../dom/host.hpp")` rend `"web/js"` ==
   `c_de`, donc l'arête est **jetée avant** que le test `".."` de `refus()` puisse la voir.
   Correctif : normaliser dans `couche()`, ou lever le filtre de couche identique pour tout
   include contenant `..`.
2. ⚠️ **`scan()` ne balaie que `racine/src` : `tests/` est TOTALEMENT hors de portée**, alors que
   la justification entière de l'herméticité est un énoncé **sur les tests** (« `eval("1+2")` se
   teste sans arbre, sans réseau, sans processus »). Règle : `test_web_js*.cpp` interdit d'inclure
   `web/dom`, `web/html`, `web/paint` ; `test_web_bind*.cpp` autorisé.
3. **La phrase « les seuls fichiers qui voient `web/js` et `web/dom` sont sous `src/web/bind/` »**
   (§13.2) n'est vérifiée par rien dans `couches.py`, qui raisonne par couche. C'est la commande
   n° 6 du §25.3, ou c'est une phrase.
4. ⚠️ **Une déclaration anticipée inter-modules n'est vue par AUCUN des deux outils** (§4.7), et ce
   document en utilise une délibérément (`namespace bind { class WindowHeap; }`, §4.3). Commande
   de recensement, à sortie **nommée ligne par ligne** au rapport de la tâche 1 :
   `grep -rnE 'namespace [a-z:]+ *\{ *(class|struct) ' src/web/` — toute ligne hors de la liste
   attendue est une arête cachée.

### 18.4 Chaque règle neuve gagne son témoin — et le témoin doit passer par le code qu'il prouve

⚠️ **C'est la critique la plus lourde que la revue du 6 septembre ait rendue sur ce paragraphe.**
La première rédaction logeait le témoin `web/js/../dom/host.hpp` dans `essai()` — or `essai()`
fabrique ses tuples à la main et les passe **directement** à `refus()` (`couches.py:343`), **sans
jamais traverser `scan()`** : `grep -n 'scan(' tools/couches.py` ne rend que la définition (182) et
l'appel de `main()` (378). Le trou n° 1 est **dans** `scan()`. Le témoin était donc **vert avant et
après** le correctif qu'il devait prouver — une sonde aveugle au défaut qu'elle couvre, la
quatrième du chantier. Le même défaut frappait le trou n° 2, hors de `scan()` lui aussi.

**D'où DEUX moitiés d'épreuve :**

- **`essai()` actuel, tuples fabriqués** — il éprouve `refus()` : les prédicats, `EN_TETES`,
  la liste blanche.
- **`essai_disque()`, neuve** — elle écrit dans `/var/tmp` un **arbre-témoin minuscule** et appelle
  **`scan()`** dessus : un `#include "web/js/../dom/host.hpp"` sous `src/web/js/`, un
  `#include "web/dom/document.hpp"` sous `tests/test_web_js_faux.cpp`. Les deux arêtes doivent
  ressortir. ⚠️ **La tâche 1 consigne que cette moitié ÉCHOUE avant les correctifs des trous n° 1
  et n° 2** — rouge, puis vert. Sans ce rouge consigné, elle ne prouve pas qu'elle mord.

`EN_TETES` a un mode d'échec que les paires n'ont pas : **refuser trop**. D'où les négatifs.

- **Positifs** (neuf) : `web/js → web/html` ; `web/js → web/engine` hors table ; `web/bind →
  web/html` ; `web/bind → web/engine` hors table ; `web/paint → web/js` ; **`web/css → web/js`** —
  un module qui **n'existe pas**, et c'est LUI qui éprouve la moitié « par défaut » ;
  `web/js → daemon` ; **`web/bind → daemon`** (la boucle `daemon` de `couches.py:115-117` énumère
  huit modules et n'a ni l'un ni l'autre : un témoin pour chacun attrape la retouche minimale qui
  n'ajouterait que `web/js`) ; **`render → web/dom`** (la règle du hors-`web/`).
- **Négatifs** (six) : `web/js → web/engine via interrupt.hpp` ; `web/bind → web/js` ;
  `web/bind → web/dom via web/dom/host.hpp` ; `web/engine → web/bind` ;
  `web/js → common via common/overloaded.hpp` ; `apps/browser → web/wire`.
- **Sur disque** (deux) : le `..` sous `src/web/js/`, l'include interdit sous `tests/`.

⚠️ **Sans les négatifs, la règle neuve casse la tâche 1 du jalon** en refusant trop.

### 18.5 Ce que ça rend possible, et c'est le critère du module

`tests/test_web_js.cpp` n'inclut que `harness.hpp`, `web/js/js.hpp` et
`web/engine/interrupt.hpp`. Le cas d'ouverture est littéralement :

```cpp
TEST(web_js_eval_adds_two_numbers_without_a_document) {
  js::Heap tas;
  js::Vm   vm(tas, tas.new_object(nullptr));
  Interrupt in;
  const js::Completion c = vm.eval(u"1+2", in);
  CHECK(c.kind == js::Completion::Kind::Normal);
  CHECK(js::is_number(c.value));
  CHECK_EQ(js::as_number(c.value), 3.0);
}
```

**Aucun arbre, aucun réseau, aucun processus, aucun fichier.**

---

## 19. Erreurs et diagnostic visible

### 19.1 Cinq issues, et elles n'ont pas la même suite chez l'appelant

`ScriptOutcome::Kind` est **quinaire** comme `WriteOutcome` est ternaire, et pour la même raison :
« ça a raté » et « on m'a coupé » n'ont pas la même suite. Un `bool` ferait reprendre l'analyse
sur un script coupé au milieu de ses écritures.

| Issue | Ce qui l'a produite | Rangée ? | L'analyse reprend ? |
|---|---|---|---|
| `Completed` | fin normale | non | oui |
| `Threw` | exception non rattrapée, ou erreur de syntaxe | **oui**, avec le message et la ligne | **oui** — un script cassé ne gèle pas la page |
| `Interrupted` | `Interrupt::stopped()` | non | **NON** — c'est le seul cas |
| `Aborted` | `kMaxSteps`, tas plein sous pression (après une collecte et un rejeu de l'instruction refusée, §9.2 ; les exceptions nommées, un refus sans pression et la `SyntaxError` de `eval()` avortent sans rejeu), script > `kMaxScriptBytes` | **oui**, nommant la borne franchie | oui |
| `Refused` | `<script src>` | **oui**, « aucun réseau avant le jalon 5a » | oui |

⚠️ **La pile pleine n'est PAS dans `Aborted`** — la première rédaction l'y mettait, contre le §9.1.
Une récursion trop profonde est une faute **du script**, que le script doit pouvoir rattraper :
c'est une `RangeError` (« pile d'exécution épuisée »), comme dans tout navigateur, et elle devient
`Threw` si rien ne l'attrape. `Aborted` reste réservé au budget et au tas, où laisser le script
rattraper ne ferait qu'aggraver la cause.

⚠️ **Un script qui échoue n'empêche jamais la page de se lire.** C'est la même doctrine que le
tokeniseur, qui ne s'arrête sur aucune malformation.

### 19.2 `ScriptReport` — hors du DOM, et sous `web/paint`

Trois canaux ont été pesés, deux sont des pièges :

- **Attribut sur le `<script>`** (`data-termos-js`) — invalidation automatique par `touch()`,
  mais **le script le lit par `getAttribute`**, et surtout **la sérialisation canonique des
  fixtures html5lib compare les attributs** : chaque fixture à script divergerait. Et
  `Mutation::set_attr` rendrait **faux** sur un `<script>` que le script a lui-même détruit, donc
  le diagnostic disparaîtrait sans bruit. **Rejeté.**
- **Nœud Text enfant du `<script>`** — même problème de sérialisation, et il ment sur le contenu.
  **Rejeté.**
- **Retenu : un rapport HORS DOM, en-tête FEUILLE sous `web/paint`.** Même motif que
  `write_outcome.hpp` au J2, et **sous `web/paint` et non `web/bind` parce que
  `ReadingModeBuilder::rebuild()` doit le NOMMER dans sa signature, et que `web/paint → web/bind`
  est une arête interdite.**

```cpp
// src/web/paint/script_report.hpp -- FEUILLE : n'inclut que web/dom/node.hpp.
class ScriptReport {
 public:
  void note(dom::NodeId script, std::string message_utf8);   // borné à kMaxMessageBytes
  [[nodiscard]] const std::string* message_for(dom::NodeId script) const;
  // ⚠️ S'INCRÉMENTE À CHAQUE note() : c'est la CINQUIÈME clé de péremption d'un
  // Block, à côté de built_at_revision / built_at_cols / built_at_first /
  // built_at_last (vérifié : display_list.hpp porte exactement ces quatre).
  // Sans elle, un bloc <script> déjà bâti NE SE REBÂTIT JAMAIS, le message
  // n'apparaît pas, et l'utilisateur voit une page silencieusement incomplète.
  // Le J2 a déjà payé ça DEUX fois (built_at_first, built_at_last).
  [[nodiscard]] uint64_t revision() const;
  static constexpr size_t kMaxMessageBytes = 512;   // il devient une RANGÉE
};
```

`Block` gagne `uint64_t built_at_report = 0;` et la signature devient :

```cpp
[[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols, Interrupt& in,
                           const ScriptReport& reports, DisplayList& out);
```

La branche `<script>` de `build_block()` rend alors : **rien du tout** si le script a réussi ;
`⟨JavaScript : <message>⟩` en `attr::Dim`, `offset = kNoSource`, si `message_for(owner)` est non
nul.

⚠️ **ET UN `<script>` DU `<head>` N'ATTEINT JAMAIS CETTE BRANCHE — la première rédaction ne le
voyait pas.** `build_block()` ne voit que les propriétaires rendus par `block_owners()`, qui **part
de `doc.body()`** (`reading_mode.cpp:390-394`) ; le fichier l'écrit lui-même (`:35-37`, « un
`<script>` du `<head>` reste invisible malgré tout »). Or un `<script>` de tête **s'exécute bien**
au J3 : `tree_builder.cpp:390` rend `RunScript` sans aucun test d'emplacement. Sans correctif, la
décision 6 — exception non rattrapée → rangée visible — et les trois issues à rangée du §19.1
(`Threw`, `Aborted`, `Refused`, donc **tous les `<script src>` de tête**) seraient **muettes** pour
tout script placé dans `<head>`. Un script de tête qui lève laisserait une page inchangée, sans une
ligne de diagnostic.

**Tranché : `block_owners()` gagne une passe sur `doc.head()`, réservée aux `<script>` qui portent
un `ScriptReport`.** Leurs rangées sortent **en tête de page**, avant le contenu du corps, dans
l'ordre du document. Un `<script>` de tête **réussi** reste invisible, comme aujourd'hui. Cas :
`web_paint_reading_mode_shows_a_failing_head_script` — un `<script>` de tête qui lève produit sa
rangée ; un `<script>` de tête qui réussit n'en produit pas. (L'autre issue, déclarer les scripts
de tête muets au §20, a été écartée : `<head>` est l'un des deux emplacements légaux d'un script,
et la décision 6 ne fait pas d'exception d'emplacement.)

### 19.3 ⚠️ La rangée du J2 doit DISPARAÎTRE — planifié, pas subi, et recensé juste

`reading_mode.cpp` sème en dur « ⟨script ignoré : aucun moteur JavaScript avant le jalon 3⟩ » pour
tout `<script>` **propriétaire de bloc**, c'est-à-dire descendant de `<body>`. Au J3, c'est **une
affirmation fausse sur chaque page scriptée**. Elle doit être supprimée, et **c'est la tâche 0 du
jalon** — une rupture planifiée, pas une surprise à la tâche 9.

⚠️ **La première rédaction recensait faux dans les deux sens** (« son cas » et « les golden à
reprendre »). Le recensement réel, `grep -rn 'script ignor' tests/` rendant sept lignes :

| Cas | Ce qu'il asserte | Ce qu'il devient |
|---|---|---|
| `web_paint_reading_mode_says_a_script_was_ignored_instead_of_hiding_it` (`test_web_paint.cpp:1387`) | la **présence** de la rangée, et sa **chaîne exacte** (`:1395`) | **rouge** — réécrit pour la rangée de diagnostic du §19.2, ou supprimé |
| `web_paint_reading_mode_folds_the_ignored_script_row_instead_of_losing_it` (`:1421`) | la présence | **rouge** — idem |
| `web_page_html_a_page_with_two_scripts_finishes_its_layout` (`test_web_page.cpp:901`) | la présence, dans la grille peinte (`:928-930`) | **rouge** — son assertion de fin devient la nouvelle rangée, ou disparaît |
| `web_paint_reading_mode_never_paints_the_body_of_a_script` (`:1413`) | une **absence** | reste vert |
| `web_paint_reading_mode_ignores_a_script_that_lives_in_the_head` (`:1437`) | une **absence** | reste vert, ⚠️ mais **vacuant** sur la rangée retirée ; il garde son sens pour la passe de tête du §19.2 (un script de tête **réussi** reste invisible) |

**Aucun golden n'est touché** : les quatre fixtures de `test_web_paint_golden.cpp` sont
`tests/vectors/lecture/{titres,listes,citation,emphase}.html`, et
`grep -rln 'script' tests/golden/ tests/vectors/lecture/` ne rend **aucun fichier**. ⚠️ Ce n'est pas
un détail : le comparateur **réécrit** les attendus quand `UPDATE_GOLDEN` est posé, donc annoncer
des golden à reprendre aurait **invité à régénérer huit fichiers que rien ne devait changer**.

---

## 20. Hors périmètre du langage — le § que ni le maître ni le J2 n'écrivent

Le §16 du maître ne parle que de réseau et de crypto ; le §14 de la spec du J2 ne parle que de
HTML et de DOM. **Ceci est le hors-périmètre de JavaScript, dit une fois.**

### 20.1 Les trois écarts DÉLIBÉRÉS avec ECMA-262

Ce sont des endroits où le moteur fait sciemment autre chose que ce que la norme prescrit. Il n'y
en a que trois, et les nommer est le prix de pouvoir dire « conforme » du reste.

1. **La sémantique du mode strict n'est pas appliquée** (§5.3). La directive est reconnue et
   ignorée. C'est l'écart le plus susceptible de faire dire « ce site ne marche pas ».
2. **Les bornes de ressources peuvent interrompre un programme que la norme dit devoir
   terminer** : `kMaxSteps`, `kMaxStack`, `Str::kMaxLength`, `kMaxNestingDepth`, le plafond du
   tas, et surtout **`kMaxBacktrackSteps`** — un appariement de motif peut lever au lieu de rendre
   un résultat (§11.4). Chacune produit un **refus nommé**, jamais un résultat faux.
3. **Les mappings de casse CONDITIONNELS ne sont pas appliqués** (sigma final, règles turques),
   et `toLocaleUpperCase`/`toLocaleLowerCase` sont des alias (§11.7).

### 20.2 Ce qui n'est PAS un écart, bien qu'on puisse le croire

- **L'ordre d'énumération de `for…in`** : ES5.1 ne le spécifie pas. L'ordre d'insertion est un
  choix licite, et il est **stable et testé**.
- **Une date non-ISO rend `NaN`** : la norme dit « dépendant de l'implémentation ».
- **`Function.prototype.toString`** rend un texte de remplacement : la norme le laisse libre.
- **`arguments` EST lié aux paramètres** (`arguments[0] = 1` change `a`), comme ES5.1 non strict
  l'exige — réalisé par un **objet exotique** (`CellKind::Args`, précision posée au plan le
  6 septembre) qui tient son maillon et les noms des paramètres. La première rédaction disait
  « des accesseurs » : un accesseur est une fonction, il n'en existe pas avant la phase B, et
  surtout ce serait **moins** juste — ES5.1 veut que
  `Object.getOwnPropertyDescriptor(arguments, 0)` rende un descripteur de **données**. Il est
  **construit
  paresseusement**, seulement si le corps mentionne `arguments` **ou contient un appel direct à
  `eval`** — sans la seconde clause, `function f(a){ return eval("arguments[0]") }` lèverait, puisque
  l'occurrence vit dans une chaîne. Ce n'est pas un écart : c'est le
  choix des portées réifiées qui le rend gratuit.
- **`eval` direct déclare dans la portée de l'appelant**, comme la norme l'exige — pour la même
  raison.

### 20.3 Ce qui n'existe pas, et le dira

Tout le §2.4, plus : `Intl`, `arguments.callee` sur une fonction fléchée, `__proto__`,
`Object.observe`, `label:` sur une expression, `new Function` avec un corps qui référence une
portée locale (il compile **dans la portée globale**, comme la norme l'exige).

### 20.4 L'énoncé honnête, à écrire plutôt qu'à laisser deviner

Sur le patron de celui que le maître écrit pour la crypto :

> *Ce moteur implémente le sous-ensemble d'ECMA-262 5.1 décrit au §5, rejoue N fixtures de test262
> et M cas propres, et déclare trois écarts délibérés. Il n'a jamais été comparé à un moteur de
> production, il n'a aucun historique, et son compilateur de motifs comme son ramasse-miettes ont
> été écrits pour ce jalon.*

---

## 21. Ce qu'il faudra RÉÉCRIRE au J4 — nommé d'avance

| Ce qui tombera | Pourquoi c'est un choix J3 et pas une dette cachée |
|---|---|
| **`HostObject::property_names()` / `method_names()` rendent un `std::vector<std::string>` PAR VALEUR** | c'est la partie la plus faible de la couture du J2, et **c'est le J3 qui va la mettre en évidence** : `for (k in node)` appelle les deux et alloue une dizaine de `std::string` par tour ; O7 les appelle des milliers de fois. Au J4, `element.style` porte ~300 propriétés CSS. **La bonne réponse n'est pas de réécrire maintenant mais de MESURER au J3** (§16.3) pour que le J4 tranche sur un chiffre. Forme cible probable : `bool has_property(NodeId, std::string_view)` + énumération par index, sans allocation |
| **`js::Foreign`** | **sept** virtuelles — dont `arg_spec`, ajoutée par la revue pour porter la coercition des méthodes du pont (§13.1) — avec l'angle mort d'`atteignabilite.py` (§13.8). Au J4 il faudra une seconde classe hôte (`CSSStyleDeclaration`) et un **accès indexé** (`el.childNodes[3]`), que la signature actuelle — indexée par `Str*` — oblige à passer par une conversion nombre→chaîne. **Prévoir `get_index`/`set_index`/`length` plutôt que d'improviser** — c'est aussi ce qui débloquera `getElementsByTagName` (§2.4) |
| **Le stockage des propriétés d'`Obj`** | vecteur ordonné jusqu'à ~8 propriétés, table au-delà. **Si le seuil n'est pas posé au J3**, `for (i=0;i<1e5;i++) o['k'+i]=1;` est quadratique. L'anticiper coûte vingt lignes ; le découvrir coûte une tâche |
| **Aucune analyse de portée à la compilation** (§5.4) | résolution par nom interné à travers une chaîne d'objets. **Correct, lent, remplaçable sans changer une signature publique** |
| **Pas de générationnel, pas d'incrémental** | impossible autrement : **`RLIMIT_NPROC = 0` interdit TOUT FIL**. Un GC incrémental **mono-fil** (marquage par tranches au point de sûreté) reste possible au J4 **si** la pause monde-arrêté se voit dans le budget de 100 ms. **À mesurer, pas à supposer** |
| **La table d'internement des noms** | faible et purgée dès le J3, mais **jamais rétrécie**. Si la séparation « littéraux internés / calculés jamais » se révèle insuffisante, c'est un **rétrécissement** de table qu'il faut, pas une borne plus grande |
| **Le chantier DOM à quatre symptômes** (§10.6) | GC de sous-arbres orphelins + nettoyage de la table d'identifiants + appartenance à l'arbre + durée de vie des expandos. **Un seul chantier, J4.** La durée de vie des enveloppes en dépend : elle ne peut pas se corriger avant lui |
| **`innerHTML`, `classList`, `getElementsByTagName`, `element.attributes`** | §2.4 |
| **L'origine d'un nœud créé par script** (§17.8) | il naît avec `SourceSpan{}`. Le J3 répare le seul lecteur qui en souffre aujourd'hui (`row_of_fragment()`) ; la sélection et la copie du J4, qui lisent la correspondance cellule → nœud, devront décider ce qu'un tel nœud « est » dans la source. Dette **distincte** de `col_source` |
| **Les quatorze constantes du §16.1** | non mesurées, déclarées telles. Aucune ne se cite comme un fait avant son relevé |

---

## 22. Risques — par ordre décroissant de dégât

**1. Le script exécuté depuis `pump()` — la page perd son contenu écrit, EN SILENCE.**
C'est le réflexe, parce que la branche `case Action::RunScript` a le `PendingScript` sous la main.
Elle élargirait la fenêtre `in_pump_` d'une instruction à la durée entière du script, et alors
**chaque** `document.write` rendrait `NoInsertionPoint`, que `DomHost` traite (à raison) comme un
non-échec. Le script se termine, l'arbre est valide, rien n'est journalisé, **et la moitié de la
page a disparu.** Le seul cas qui discrimine vérifie que le `<b>` écrit est **dans l'arbre**.

**2. Le rejeu d'un script interrompu.** Si `HtmlPage` appelait `resume_after_script()` sur
`Interrupted`, ou si `continue_script()` n'existait pas, chaque interruption **doublerait** les
effets de bord. Symptôme : une page avec deux fois trop de nœuds, grammaticalement correcte, sans
erreur, sans plantage. ⚠️ **Et il arrive AUSSI par une porte qu'on ne regarde pas** :
`maybe_restart_encoding()` en fin de corps de boucle (R7). **Les deux se ferment ensemble.**

**3. La perte silencieuse par poignée en cache morte** (§17.1, moitié 2). `head_.valid()` sur un
mort → rempilé sur `open_` → `insert_before` refuse → le `(void)` avale → le contenu écrit
disparaît, l'arbre reste valide, `title()` ne rend rien.

**4. La table d'enveloppeurs indexée par `index` au lieu du `NodeId` empaqueté.** Un créneau
recyclé rendrait l'**ancien** enveloppeur au **nouveau** nœud : `node.nodeName` rend un nom
plausible et faux, sur un nœud qui existe. **Ni le compilateur, ni ASan, ni aucun oracle
structurel ne le voient.** `free_` étant LIFO, le recyclage est **immédiat**.

**5. La pile d'opérandes en `std::vector<Value>`** (§9.1). `argv` pend au premier `push_back` qui
réalloue.

**6. Une racine PERSISTANTE oubliée** (§10.2). Symptôme : un `Obj*` libéré pendant qu'un membre
C++ le tient → UAF en Release, visible sous ASan une fois sur dix. **La seule preuve est le mode
torture sous ASan sur toute la campagne** (§10.3). Le `grep` du §10.2 est un filet **grossier** —
la revue l'a mesuré aveugle à trois formes de membre sur quatre dans sa première rédaction — et il
ne se cite pas comme une preuve.

**7. Le tas PARTAGÉ entre onglets** (§4.4). Si `Vm::dispatch()` collectait avec **ses seules**
racines, les objets de l'onglet B seraient balayés pendant que A tourne : un SIGSEGV **dans un
onglet qui n'a pas de script en cours**, non reproductible. Cas dédié : **deux documents, allouer
dans l'un, collecter depuis l'autre, vérifier que le premier n'a rien perdu.**

**8. ⚠️ Le quadratique de `document.write` — c'est le quadratique DU J3, il est structurel, et il
n'a AUCUN garde aujourd'hui.** §16.3, mesure n° 1. **`kMaxWrittenBytes` ne borne rien ici**, et ce
qui sauve le J3 est **un accident** qui disparaît au J5a.

**9. `kMaxWrittenBytes` devient MESURABLE, donc il DOIT être mesuré.** Le J2 écrit noir sur blanc
« NON MESURÉ, NON MESURABLE AU J2 — ne pas le citer comme un fait ». ⚠️ Et `written_` **n'est
jamais remis à zéro** : quota cumulatif, qu'un redémarrage d'encodage remet à zéro en recréant
l'`InputStream`.

**10. `kMaxSteps` mal calibré.** Trop bas : des pages légitimes se font couper au milieu, et le
symptôme (« la page se charge à moitié ») est **indistinguable d'un bogue d'analyse**. Trop haut :
`while(1)` brûle un cœur pendant des minutes. **Et le premier relevé mentira** (§16.2).

**11. Le retour arrière catastrophique** (§11.4). Sur une page hostile, `/(a+)+b/` est **trois
caractères** qui coûtent 2³⁰ pas. C'est le risque neuf que l'arbitrage `RegExp` a acheté, et sa
seule parade est la borne — donc **la borne doit être mesurée avant d'être crue**.

**12. Une intégrée auto-hébergée fausse** (§12.3). Elle est écrite en JavaScript, donc **elle
n'est ni typée, ni relue par le compilateur C++, ni couverte par `-Werror`**. Une faute dans
`Array.prototype.sort` rend un tableau plausible et mal trié. **Parade : le corpus test262 du §24
la couvre mieux que n'importe quelle relecture**, et O6 vérifie qu'elle est au moins **exécutée**.

---

## 23. Ce qui est livré sans appelant, et ce qui reste orphelin

### 23.1 ⚠️ Méthode de recensement — ne recopier aucun chiffre

```
grep -rn "ORPHELINE DÉCLARÉE" src/   | wc -l    ->  21   (tous sous src/web/)
grep -rn "ORPHELINE DÉCLARÉE" tests/ | wc -l    ->   2
```

Un **paragraphe** n'est pas une **entrée** du §15.1 de la spec du J2 (treize entrées, dont
plusieurs couvrent plusieurs symboles), et plusieurs symboles ne portent aucun paragraphe (les
cinq virtuelles, les énumérateurs de `HostStatus`). **Ce qui suit compte des SYMBOLES, et le
recompte se refait à l'ouverture du jalon.**

### 23.2 FERMÉES par ce jalon, avec un appelant de PRODUCTION réel

Le tableau du §3.1 porte **seize** coutures, et le J3 leur livre à toutes un appelant de
production ; s'y ajoutent les six `HostStatus`. `DomHost` tombe **en bloc** : classe, constructeur,
cinq virtuelles, `set_write_hook()` et `collect_text()`. ⚠️ **Le compte qui fait foi est celui des
SYMBOLES, refait à l'ouverture du jalon par la méthode du §23.1** — pas celui-ci. La première
rédaction écrivait « douze des quinze entrées qui attendaient le J3 » : chiffre **recopié** de la
conception amont, et dont le frère (« 30 orphelines, dont 15 attendent le J3 ») est rangé au §27.2
parmi les affirmations **fausses**, une ligne sous l'avertissement « ne recopier aucun chiffre ».

### 23.3 ⚠️ NON fermées — et je refuse de leur fabriquer un appelant

| Symbole | Pourquoi le J3 ne la ferme pas | Producteur réel |
|---|---|---|
| **La branche de rebasage d'`InputStream::compact()`** | **§27.1 — MESURÉ.** `next()` compacte après chaque octet, donc `pos_ <= compact_at_` est un invariant au repos, et le `compact()` d'`insert_at()` est un **no-op garanti** au seuil de production | **J5a** — une tranche réseau qui `append` pendant qu'un script écrit, c'est-à-dire le premier moment où une consommation et une insertion coexistent |
| **`WriteOutcome::NoInsertionPoint`** | ses deux seuls chemins sont `in_pump_` (impossible, R1) et `insertion_points_` vide (impossible : le `push` précède l'exécution). Le `document.open()` implicite reste **non écrit et non écrivable** | J7 |
| **`HtmlParser::has_insertion_point()`** | conséquence directe : son lecteur annoncé est le discriminant « en analyse » / « `document.open()` implicite », qui n'existe pas | J7 |
| **Profondeur ≥ 2 d'`insertion_points_`** | R6 : les scripts ne s'imbriquent pas au J3, la pile reste à hauteur **1** | J5a ou J7 |
| **`Document::attr_names_for_tests()`** | son commentaire annonce `element.attributes`, **que je n'implémente pas** : `getAttribute`/`setAttribute` couvrent le critère, et l'ajouter pour éteindre un marqueur serait de la surface non exercée. **Le paragraphe est CORRIGÉ, pas retiré** | J4 |
| `InputStream::unconsume()` | le tokeniseur « reconsomme » sans reculer ; la machine n'a aucun flux d'octets. ⚠️ Définie **en ligne** : `atteignabilite.py` ne la verra jamais, son seul filet est son paragraphe | aucun connu, sans date |
| `Document::Document()` par défaut, `doctype()`, `force_quirks()` | hors périmètre | J4 |
| `Page::text_in_range()` / `source_at()` | hors périmètre. ⚠️ **Disparues de `balayage.py` par homonymie** avec `DisplayList::text_in_range()` : une disparition n'est pas une preuve d'appelant | J4 |
| Sens « frontière de RÉSEAU » de `ParseStatus::NeedInput` | hors périmètre | J5a |

### 23.4 Ce que le J3 livre LUI-MÊME sans appelant — et le garde qui le rend nul

**Objectif : zéro symbole neuf sans appelant de production ou suffixe `_for_tests`.** Ce n'est pas
une promesse, c'est un mécanisme, et il est **neuf** :

**O6 — LA COUVERTURE D'OPCODES ET DE NATIFS, EN ARBRE, SANS OUTIL.** `-Wswitch -Werror` garantit
qu'un opcode a une **BRANCHE** ; il ne garantit ni qu'il soit **ÉMIS**, ni qu'il soit **EXÉCUTÉ**.
Un opcode compilé mais inatteignable, ou un natif enregistré que rien n'appelle, est la version
« moteur JS » du défaut signature du dépôt — et il passerait sous `atteignabilite.py`, puisque le
lieur voit la table et croit tout atteint, **exactement comme les virtuelles**.

```cpp
// src/web/js/js.hpp
// ⚠️ SUFFIXÉS `_for_tests` PAR LA CONVENTION : écrits en production, lus par O6
// seul. Le second passage de balayage.py signalera le jour où plus aucun test
// ne les lit -- ce qu'un nom nu ne ferait pas.
[[nodiscard]] const std::array<uint32_t, kOpCount>&     op_counts_for_tests() const;
[[nodiscard]] const std::array<uint32_t, kNativeCount>& native_counts_for_tests() const;
```

Un cas unique — `web_js_oracle_o6_every_opcode_and_every_native_is_reached_by_the_corpus` —
exécute **tout** le corpus JS du jalon sur **une** `Vm` partagée et vérifie qu'aucune case ne vaut
zéro, **en NOMMANT celles qui valent zéro**. Un opcode ajouté sans être émis fait rougir la suite
**le jour même**. C'est le premier garde du dépôt qui ferme le défaut signature **par construction
plutôt que par relecture**, et il coûte une incrémentation par instruction — **à mesurer au banc**,
à côté du `in.poll()` déjà présent.

**Suffixés `_for_tests`, donc hors du compte** : `Vm::runs_refused_for_tests()`,
`Vm::safepoints_for_tests()`, `Heap::set_limits_for_tests()`, `Heap::set_gc_stress_for_tests()`,
`Heap::live_bytes_for_tests()`, `Heap::collections_for_tests()`,
`PageBindings::log_dropped_for_tests()`, `DomBridge::wrappers_for_tests()`,
`TreeBuilder::insertions_refusees_for_tests()`,
`HtmlParser::scripts_dropped_after_html_for_tests()`, `Document::set_gen_for_tests()`.

### 23.5 Orphelines NEUVES créées par ce jalon — déclarées d'avance

- **Aucune garde de réentrance sur `Vm::dispatch()`** — je ne l'écris pas (R5). Elle s'écrira au
  J7 **avec** son producteur, et ce paragraphe devra être retiré ce jour-là.
- `js::Foreign::last_error()` n'a qu'un appelant (la machine), et c'est suffisant.
- `js::RootSource` / `js::WeakHolder` ont **deux implémentations chacune** au J3
  (`Vm` + `DomBridge` + `WindowHeap` d'un côté, `DomBridge` + la table d'internement de l'autre) :
  aucune n'est orpheline.
- ⚠️ **`js::Clock` et `js::RandomSource` ont chacune UNE implémentation en production et UNE dans
  `tests/`.** C'est le patron imposé par le §15.6 du maître, et **un cas doit asserter que le
  défaut est bien l'implémentation réelle** — sinon la couture de test devient la production sans
  que rien ne le dise.

---

## 24. Tests et oracles

### 24.1 La règle de nommage, et pourquoi elle mord

Préfixes : `web_js_*`, `web_bind_*`, `web_page_html_*`, `web_dom_*`, `web_paint_*`. **Le nom d'un
cas est une PROMESSE** : `..._resumes_it_does_not_replay_it` doit asserter le **compte de nœuds**,
pas l'existence d'un drapeau. **Un test doit asserter le DÉGÂT, pas le symptôme** — c'est la leçon
du J2, et elle est la seule raison pour laquelle plusieurs cas de cette spec sont formulés en
« vérifie que X est dans l'arbre » plutôt que « vérifie que le compteur vaut 0 ».

⚠️ **Une statistique de garde doit mesurer la CONJONCTION que le nom du cas promet**, pas ses
conjoints séparément : au J2, un oracle publiait 2 739 compactions **et** 21 insertions, les deux
vraies, la conjonction jamais.

### 24.2 O5 — l'équivalence de `DomHost`, étendue

Les deux tables (`property_names`, `method_names`) et les six verbes s'étendent **ensemble**
(§13.7). Le fuzzeur d'O5 les couvre sans qu'on touche à sa graine — **et c'est un test à faire, pas
une croyance** : la première tâche qui étend `DomHost` doit relancer O5 et **dire** qu'il est passé.

### 24.3 O6 — couverture d'opcodes et de natifs

§23.4. **Livré par la tâche qui livre la machine, jamais après.**

### 24.4 O7 — l'équivalence de l'interface étrangère, contre un FAUX hôte

`DomBridge` ne prend qu'un `dom::HostObject&`, donc il se construit **sans `Document`** : c'est ce
qui rend O7 possible, et c'est aussi ce qui donne enfin à `HostObject` une **seconde
implémentation** — ce qu'une interface abstraite doit avoir pour prouver qu'elle en est une.

O7 mesure la **conjonction** : pour tout nom de l'**union** — les deux tables annoncées par l'hôte,
**plus la liste close des noms que le pont ajoute lui-même, qui est `{currentScript}`** (§13.7) — le
verbe correspondant répond `Ok` ; pour un nom tiré d'une graine écrite en dur et **hors** de cette
union, `NoSuchProperty`. **Pas les tables séparément.** (`console` et `window` n'y sont pas : ce sont
des propriétés de l'objet global, qui ne traversent jamais le pont, et elles ont leur cas propre.)

O7 porte aussi les deux témoins de la **table de coercition** du §13.7 : `document.write(42)`
écrit `"42"`, et `appendChild(n)` reçoit l'enveloppe **non coercée**.

⚠️ **O7 doit porter un témoin de POIGNÉE MORTE explicite**, sinon il hérite de la vacuité d'O5 :
l'équivalence est **vacuement vraie** sur un nœud détruit, puisque les deux tables rendent `{}`.
C'est exactement le trou du §13.1, et O7 est le seul filet qui le voit.

### 24.5 Le corpus test262 — la décision de vérification la plus lourde du jalon

**Le précédent existe et il a payé** : le J2 rejoue les fixtures html5lib, vendues dans
`tests/vectors/html5lib/` (108 Ko au total pour tout `tests/vectors/`), lues par
`test_web_html5lib.cpp` avec `TERMOS_VECTORS_DIR` puis `__FILE__` en repli. Le §3.2 du maître écrit
la règle : **« les vecteurs de test sont de la donnée, pas de l'implémentation »**.

**Retenu, en deux moitiés, et la seconde existe pour que la première ne mente pas :**

1. **Un sous-ensemble VENDU**, choisi par une **règle écrite** — les zones où une erreur est
   silencieuse plutôt que bruyante : l'insertion automatique de point-virgule, `RegExp`
   (ECMA-262 §15.10 entier), `ToString` des nombres, la portée de `with`/`eval`, les attributs de
   propriété, l'objet `arguments` lié, la remontée des déclarations. **Quelques centaines de
   fichiers, pas des milliers** : le dépôt ne doit pas passer de 108 Ko à des dizaines de Mio de
   vecteurs.
2. **La suite ENTIÈRE, en option**, par `TERMOS_TEST262_DIR` sur une copie hors dépôt, avec un
   fichier d'attentes pour les échecs connus.

⚠️ **Un test qui se saute en silence quand une variable d'environnement manque est exactement le
défaut que ce projet chasse.** Parades, toutes les deux obligatoires : le rejeu **imprime le
nombre de fichiers sautés**, et **un cas assère que le sous-ensemble vendu, lui, a bien tourné** —
il est toujours là, il ne dépend d'aucune variable.

⚠️ **Le harnais de test262 est du JavaScript** (`assert.js`, `sta.js`, `propertyHelper.js`) : le
faire tourner **est en soi un test du moteur**, et c'est une bonne nouvelle plutôt qu'un problème —
mais ça veut dire qu'un échec du harnais se présente comme un échec de mille fixtures. **La
première tâche qui le branche doit d'abord faire passer `assert.js` seul, et le dire.**

### 24.6 Fuzzing

Sur le patron de `test_web_html_fuzz.cpp` : **entrée arbitraire, aucune sortie attendue, un seul
critère — ne pas planter, ne pas boucler, ne pas dépasser une borne sans la nommer.** Trois
cibles : la source JavaScript, le motif d'expression régulière (**la cible la plus rentable du
jalon**, parce que son analyseur est neuf et son espace d'entrée petit), et l'aller-retour
`pack`/`unpack` sur un `NodeId` fuzzé.

### 24.7 Le mode torture, et les bancs

- **Toute** la campagne `web_js_*` et `web_bind_*` rejouée avec `set_gc_stress_for_tests(true)`,
  **sous ASan** (§10.3).
- `test_web_js_bench.cpp` : les quatorze constantes du §16.1, protocole du §16.2. ⚠️ **Un banc n'est
  pas un test** : il imprime, il n'échoue pas sur un seuil — le J2 a déjà tranché ça.

---

## 25. Ordre de construction

### 25.1 Le principe, et la découpe en deux plans

**Le langage d'abord, entièrement hermétique et entièrement testé, AVANT que le pont n'existe.**
C'est ce qui rend l'herméticité vérifiable plutôt qu'aspirationnelle : si `web/js` compile et
passe sa campagne alors que `web/bind` n'a pas une ligne, l'arête interdite ne peut pas avoir été
creusée.

**Tranché le 6 septembre 2026 : un seul jalon, `RegExp` construit en SATELLITE.**

- La première rédaction mettait le jalon en **seize** tâches, dont une — `RegExp` — que le même
  document chiffrait à « un tiers du jalon ». Les deux ne pouvaient pas être vrais ensemble, et le
  plan aurait été écrit sur une granularité fausse. À la granularité du J2 (treize tâches dont une
  seule valait « le tokeniseur complet »), ce jalon vaut **trente-cinq à quarante-cinq** tâches.
- **Pourquoi pas J3a / J3b** (langage, puis pont) : le J3a ne montrerait **rien** à l'écran — le
  reproche fait à la livraison du J1, que le maître a gravé en « il faut le dire avant, pas
  après ».
- **Pourquoi un satellite** : `web/js/regex` est un vrai module **feuille** — il ne dépend que des
  valeurs, de la table de casse et d'`Interrupt`, ni du compilateur, ni de la machine, ni du pont.
  Il se construit et se teste seul, contre son fuzz et la partie §15.10 de test262, exactement
  comme le maître (§13) traite TLS et les images. **Il a son propre plan**, démarrable dès que les
  tâches 2 et 10 du plan principal sont livrées.
- ⚠️ **La condition qui rend la découpe honnête : le J3 NE SE CLÔT PAS sans le satellite
  fusionné.** Sans elle, `replace`, `split` et `match` seraient livrées dans leur seule forme à
  chaîne — des méthodes qui existent, marchent sur les cas simples, et donnent un résultat faux sur
  ce qu'on leur passe en vrai. Le §11.1 refuse exactement ça. Le critère de fin du jalon (§1) inclut
  donc la campagne du satellite.

### 25.2 Le plan principal — trente et une tâches

⚠️ **Avant d'écrire le plan, deux mesures** (§16.3, n° 1 et n° 2) : le quadratique de
`document.write` et le coût de `for (k in noeud)`. Elles sont faisables **aujourd'hui** sur le seul
J2, et leurs chiffres entrent au plan.

| # | Tâche | Pourquoi ici |
|---|---|---|
| **0** | **Retirer la rangée « ⟨script ignoré⟩ »** : trois cas rouges réécrits ou supprimés, **aucun golden** (§19.3) | une rupture planifiée en tête de jalon, jamais une surprise |
| 1 | `couches.py` (prédicats câblés, hors-`web/` en règle, `tests/` balayé, `..` normalisé, `essai_disque()` **rouge-puis-vert**, neuf positifs, six négatifs, deux sur disque) **et `tools/hermeticite.py`** avec son épreuve (§4.7) | l'outil **avant** le code qu'il garde, sinon la première arête se creuse pendant qu'on l'écrit |
| 2 | Valeurs, cellules, chaînes, objets : `value`, `string`, `object`, les cinq formes et le `switch` de destruction exacte | |
| 3 | Le tas : marqueur à pile explicite, tables faibles, `collect_when_idle`, **le mode torture**, et la **mesure n° 3** (pause) | le tas **avec** son mode torture, jamais après |
| 4 | Le lexeur, ASI comprise, avec son poll | |
| 5 | L'analyseur descendant, `kMaxNestingDepth` et son cas | |
| 6 | Le compilateur, `Chunk`, la table d'opcodes **à taille déduite** (§6.3) | |
| 7 | La machine (1) : trames, appels, `Step::Pushed`, **rembobinage de `pc_`** et coercition en place (§9.2), point de sûreté, `kMaxSteps` | `eval("1+2")` passe ici, sans arbre |
| 8 | La machine (2) : les **trois natures de maillon** (§5.4), `with`, `eval` direct, `arguments` lié | |
| 9 | La machine (3) : exceptions, `try`/`catch`/`finally`, les constructeurs d'erreur | |
| 10 | `number.hpp` (ToString/ToNumber, §6.4) **et `case_table.hpp` généré** | bloquent la bibliothèque **et** le satellite |
| 11 | Natifs C++, par famille : `Object`, `Function` (`call`/`apply`/`bind` au répartiteur, §12.1), `Array` dense, `String`, `Number`, `Boolean`, `Math`, et les **attributs porteurs** (§12.9) | |
| 12 | L'amorce auto-hébergée, les intrinsèques `%nom`, la table des noms connus (§12.2) | |
| 13 | `JSON` | |
| 14 | `Date`, `Clock`, `RandomSource`, `Math.random` — avec les deux cas de défaut réel | |
| 15 | `console` et son anneau | |
| 16 | **O6** — couverture d'opcodes et de natifs | à la tâche qui ferme la machine, jamais après la revue |
| 17 | test262 : le harnais (`assert.js` seul d'abord), le sous-ensemble vendu, le fichier d'attentes | **avant** le pont : les défauts trouvés ici sont des défauts de langage |
| 18 | `foreign.hpp`, `DomBridge`, `convert`, le codec, `arg_spec`, **O7** contre un faux hôte, et la **mesure n° 4** (codec) | toujours sans `Document` |
| 19 | Les six verbes de `DomHost`, `Mutation::remove_attribute()`, la table de coercition, `kMaxTextContentBytes` dans `collect_text()`, l'extension d'O5 | |
| 20 | `WindowHeap`, `engine::JsRuntime` **déclaré avant `tabs_`**, `PageBindings` (injection de `Clock`/`RandomSource`, `ready()`), `make_page`, la virtuelle de journal sur `Page` **et son implémentation dans `PlainTextPage`** | deux des trois signatures J2 touchées (§4.3) |
| 21 | `HtmlPage::layout()` : la branche de reprise, le crochet, R7, `note_script_outcome`, `ready()` | **le point de branchement, et le risque n° 1** |
| 22 | `ScriptReport`, `built_at_report`, la rangée, **la passe de tête** (§19.2), la signature de `rebuild()` | la troisième signature J2 touchée |
| 23 | §17.1 — la revalidation par la liaison, les **quatre** poignées en cache, `parent_of()` | |
| 24 | §17.2 — `element_by_id()` | |
| 25 | §17.3 — `Mutation::kMaxDepth` | |
| 26 | **§17.4 — le rebouclage de `gen`** (arbitré le 5 septembre ; la première rédaction n'avait aucune tâche pour lui) | |
| 27 | §17.5 — le compteur des scripts après `</html>` | |
| 28 | §17.8 — `row_of_fragment()` sur un nœud sans origine | |
| 29 | Les corrections de prose du §17.7 | |
| 30 | Les bancs, les quatorze constantes du §16.1, le recompte des orphelines, la **revue finale en tranches** | |

### 25.2 bis Le plan satellite — `web/js/regex`, six tâches

| # | Tâche | Dépend de |
|---|---|---|
| R1 | Grammaire et compilateur de motifs, **`kMaxPatternBytes` et la borne de profondeur** (§11.3) | tâches 2, 10 |
| R2 | La machine de retour arrière : pile explicite, compteurs, **anticipations atomiques**, captures (§11.2, points 1 à 6), `kMaxBacktrackSteps`, poll | R1 |
| R3 | La casse : `Canonicalize` sur la table générée | R1, tâche 10 |
| R4 | L'objet `RegExp`, `exec`/`test`, `lastIndex` (écrit **après** l'appariement, §11.5), les littéraux | R2, tâches 3, 7 |
| R5 | `String.prototype.{match, replace, search, split}` à motif | R4, tâche 12 |
| R6 | Le fuzz de l'analyseur de motifs, et test262 §15.10 | R5, tâche 17 |

⚠️ **Découper la revue finale en tranches** : 5 Critical au J1, **7 au J2**, dont aucun n'aurait
survécu à une lecture en un seul bloc.

### 25.3 La liste de vérification mécanique — des COMMANDES, pas des affirmations

⚠️ **La revue du 6 septembre a trouvé que la première version de cette liste MENTAIT à trois
endroits** : la n° 2 rendait vert sans avoir rien mesuré et était aveugle aux `..` ; la n° 4 aurait
été déclarée tenue **sur un commentaire** ; la n° 6 annonçait un résultat que le §13.6 rendait
impossible. Chaque commande ci-dessous dit ce qu'elle rend **et** ce qu'elle ne peut pas voir.

```
# 1. Les arêtes neuves sont DANS L'OUTIL, et l'outil est ÉPROUVÉ -- y compris par scan().
python3 tools/couches.py --essai     # rc=0 : neuf positifs, six négatifs, DEUX sur disque
python3 tools/couches.py --strict    # rc=0

# 2. L'HERMÉTICITÉ, PAR LE COMPILATEUR (§4.7). Sort 2 si rien n'a été mesuré.
python3 tools/hermeticite.py --essai # rc=0 : le `..` ressort, le module vide sort 2
python3 tools/hermeticite.py         # rc=0 ; rc=2 = PAS DE MESURE, jamais un succès

# 3. AUCUN CONSTRUCTEUR GLOBAL -- sur les OBJETS, pas sur l'archive (§6.3).
ls build-release/CMakeFiles/sshos_core.dir/src/web/{js,bind}/*.o | wc -l    # > 0, sinon rien n'est mesuré
nm build-release/CMakeFiles/sshos_core.dir/src/web/{js,bind}/*.o | grep _GLOBAL__sub_I_   # -> VIDE

# 4. LE CONSTRUCTEUR DE PRODUCTION DE DomHost EXISTE -- sur le TYPE, hors commentaires.
grep -rnE '^[^/]*\bdom::DomHost[[:space:]]+[a-z_]+[[:space:]]*;' src/ --include=*.hpp \
  | grep -v '^src/web/dom/host\.'                    # -> EXACTEMENT 1 ligne : bindings.hpp

# 5. UN SEUL POINT DE COLLECTE DE L'EXÉCUTION, UN SEUL PILOTE, UNE SEULE POUSSÉE DE TRAME.
grep -rn "\.collect_garbage()" src/web/              # -> 1 ligne (le point de sûreté)
grep -rn "collect_when_idle();" src/web/ | grep -v 'heap\.' | grep -v '//' # -> 2 lignes : vm.cpp (Vm::collecter_au_repos, pour Vm::eval -- revue finale de la phase A) et window_heap.cpp (⚠️ aujourd'hui : 1 ligne, window_heap.cpp n'existe pas encore -- phase C)
grep -rn "js_->run_script\|js_->continue_script" src/  # -> 2 lignes, html_page.cpp, hors du switch
grep -rn "push_frame" src/                            # -> vm.cpp seul
grep -rn "web/html" src/web/bind/                     # -> RIEN (⚠️ aujourd'hui : rc=2, le répertoire n'existe pas)

# 6. SEUL web/bind VOIT LES DEUX CÔTÉS (§13.2, trou n° 3).
grep -rl 'include "web/js/' src/ | xargs grep -l 'include "web/dom/' | grep -v '^src/web/bind/'   # -> RIEN

# 7. LES NOMS NEUFS SONT UNIQUES -- cherchés dans le RESTE de src/, à la tâche qui les introduit.
for n in cell_kind js_type as_cell units unit_at collect_garbage collect_when_idle is_set \
         foreign_get foreign_set foreign_call foreign_enumerate arg_spec jeton_suivant; do
  printf '%s ' $n; grep -rnw "$n" src/ | grep -v '^src/web/\(js\|bind\)/' | wc -l
done                                                  # -> 0 partout

# 8. ATTEIGNABILITÉ -- comparer par ENSEMBLES, JAMAIS par tailles.
python3 -u tools/atteignabilite.py --travail /var/tmp/att

# 9. web/engine N'ÉCRIT JAMAIS `js::` (§4.3) -- ni couches.py ni -MM ne le voient.
grep -rnE '^[^/]*\bjs::' src/web/engine/              # -> RIEN

# 10. LES DÉCLARATIONS ANTICIPÉES INTER-MODULES (§18.3, trou n° 4) -- aucun outil ne les voit.
grep -rnE 'namespace [a-z:]+ *\{ *(class|struct) ' src/web/   # -> la liste attendue, nommée au rapport
```

⚠️ **Sur la n° 8 : les cinq virtuelles de `DomHost` vont DISPARAÎTRE de la sortie** (§13.8). **Une
ligne qui disparaît n'est pas une preuve d'appelant** — ici elle l'est, mais **pour une raison qui
doit être écrite au rapport**, sinon le J4 relira ce delta et conclura de travers.

---

## 26. Les questions laissées ouvertes — et celles que l'utilisateur m'a laissé trancher

Le 6 septembre 2026, l'utilisateur a délégué le pilotage du jalon (« je te laisse piloter ça »).
Les quatre questions qui lui étaient posées ici sont donc **tranchées**, chacune avec sa raison,
pour qu'il puisse en retourner une sans rien relire d'autre.

| # | Question | Tranchée | Raison |
|---|---|---|---|
| 1 | `Date` en heure locale (§12.6) | **OUI, heure locale** | UTC seul rendrait `getHours()` **faux** sur toute page qui affiche une heure, sans erreur — la classe de défaut que ce projet refuse. La couture `Clock` + `TzGuard` partagé garde les tests déterministes |
| 2 | Le corpus test262 (§24.5) | **OUI** | c'est la seule parade au risque n° 12 (une intégrée écrite en JavaScript, que ni `-Werror` ni la revue ne couvrent), et la consigne est « le meilleur code possible ». Sous-ensemble vendu de quelques centaines de fichiers ; suite entière en option |
| 3 | `innerHTML` repoussé au J4 (§2.4) | **OUI, au J4** | il exige l'analyse de **fragment** et la **sérialisation** : un morceau d'algorithme HTML, pas de langage. Le faire au J3 grossirait un jalon déjà à trente-sept tâches, pour un verbe que le critère du jalon n'exige pas |
| 4 | Le tas JS partagé entre onglets (§4.4) | **OUI, partagé** | les coûts que la revue a trouvés (§10.4 bis, ordre de destruction §4.3) sont maintenant **écrits et gardés** ; revenir à un tas par document rouvrirait six sections déjà révisées, et l'alternative reste possible sans changer une signature publique |

Restent ouvertes, à qui elles appartiennent :

| # | Question | Qui | Quand |
|---|---|---|---|
| 5 | **`insertBefore`** — le plus faible des six verbes (§13.7) | implémenteur | pendant l'exécution, avec un mot au rapport |
| 6 | **Les quatorze constantes du §16.1** | la **mesure** | pendant le jalon, protocole du §16.2 |
| 7 | **La forme exacte du correctif (a) d'`element_by_id`** (§17.2) | implémenteur | à la tâche 24, avec les deux coûts au rapport |

---

## 27. Ce qui a été affirmé pendant cette conception, et qui était faux

Le J2 a livré cette section et elle a payé : *six affirmations chiffrées fausses, dans des endroits
qui font autorité, avec du code juste*. La voici pour le J3, écrite pendant la conception plutôt
qu'après.

### 27.1 ⚠️ Les trois conceptions amont déclaraient fermée la branche de rebasage de `compact()` — MESURÉ FAUX

Les trois l'inscrivaient au tableau des orphelines fermées. **C'est mécaniquement impossible**, et
le fichier le dit lui-même : `InputStream::next()` appelle `compact()` **après chaque octet
consommé** ; `compact()` sort sur `if (pos_ <= compact_at_ || pos_ <= kUnconsumeMargin) return;` ;
donc `pos_ <= compact_at_` est un **invariant au repos**, et un script ne s'exécute qu'après le
`next()` qui a consommé le `>` de `</script>`. Une écriture ne touche pas `pos_`.

**Trois conséquences pour le plan** : l'orpheline **reste ouverte après le J3** ; la conjonction
« compactions > 0 **et** insertions en milieu de tampon > 0 dans la même exécution au seuil de
production » est **insatisfaisable**, donc le cas correspondant **ne doit pas entrer au plan** ;
et l'`assert` du théorème de stabilité reste **non exercé en production**.

### 27.2 Le reste, en une ligne chacun

| Affirmation | Ce qui est vrai |
|---|---|
| « le cordon `#pragma GCC poison` isole `web/js` » | **mesuré cassé** : il échoue sur la **définition** de `NodeId` dans `node.hpp`, donc `web/bind` ne compile plus — le seul module qu'il existe pour servir. Et une déclaration anticipée le contourne proprement. Remplacé par la preuve `-MM` (§4.7) |
| « `TreeBuilder` revalide ses poignées » | il teste `.valid()` (`gen != 0`), qui reste **vrai sur un mort**. Quatre poignées hors de `open_` ne sont revalidées par rien (§17.1) |
| « `property_names()` rend la liste, donc `enumerate` peut rendre un `bool` » | les deux tables rendent `{}` sur une poignée morte, donc un `bool` ferait de `for (var k in noeud_detruit)` **zéro itération sans exception** — le seul des quatre verbes à devenir inerte au lieu de lever (§13.1) |
| « `PendingScript::src` est TOUJOURS VIDE au J2 » (le commentaire du dépôt) | **faux** : `tree_builder.cpp` le remplit. Le champ a un écrivain ; ce qui manque est le lecteur |
| « la table d'identifiants garde une poignée morte » (§12 du dossier) | **faux** : `destroy()` appelle `forget_id()`, qui **efface**, et un test gèle le comportement. Les deux résidus réels sont ailleurs (§17.2) |
| « 30 orphelines, dont 15 attendent le J3 » / « 17 » | **21 dans `src/`, 2 dans `tests/`**, recomptés. Le « 30/15 » comptait des entrées de tableau, pas des symboles |
| « `HtmlPage::layout()` a huit chemins de sortie » | elle en a **deux** au J2. Les huit sont ceux de `HtmlParser`. Le retour neuf du J3 est **le troisième de `layout()`**, jamais « le neuvième » |
| « la signature est `bind::run_script(host_, parser_.pending_script())` », annoncée **trois fois** par le J2 | **elle ne peut pas s'écrire** : elle creuse `web/bind → web/html` (§4.2) |
| « le J3 ajoute `Document::live_for_tests()` » (conception amont) | **le compteur existe déjà** : `Document::node_count_for_tests()`. Aucun symbole neuf n'est nécessaire |
| « `HtmlPage` tient un `js::Heap*` » (conception amont) | **la règle de couches que la même conception propose l'interdit** : `web/engine` ne peut pas nommer `web/js`. D'où `engine::JsRuntime` (§4.3) |
| « un moteur par fenêtre ⇒ le tas JS est partagé entre onglets » | le §6.6 du maître nomme **TLS, le DNS, les biscuits et les décodeurs**, et **pas** le tas JS. C'est une décision de ce document (§4.4) |
| « `getElementsByTagName` ferme le critère de recherche de nœud » | **il ne peut pas rendre son résultat** : `HostValue` n'a aucune alternative de liste (§2.4) |
| « il y a quatre boucles longues dans `web/js` » | **six** : la machine de motifs, depuis que `RegExp` est dedans, et le codec de frontière, que la première rédaction de cette spec oubliait encore (§15.1) |
| « `RandomSource` existe » | il n'existe **nulle part** : le maître l'**annonce** au §15.6, et le J3 est le jalon qui le crée et lui donne son premier appelant (§12.7) |
| « trois arbitrages restent à l'utilisateur » | le §14 de la conception amont en listait **quatre** sous-sections. Les quatre sont tranchés (§2.2) |

---

### 27.3 Ce que la revue du 6 septembre a trouvé DANS CETTE SPEC

La section précédente liste ce que **cette** conception a trouvé faux chez les autres. Celle-ci
liste ce qu'une revue à treize agents a trouvé faux **ici**, et c'est la plus utile des deux : elle
montre que les défauts du J2 se sont reproduits dans le document qui disait les avoir appris.

- **Une citation inventée** (`TzGuard` « selon le maître ») et **une citation fabriquée** (le
  commentaire de `revalidate_open_elements()`, soudé à une phrase du dossier) — le défaut n° 2 du
  J2, deux fois. §12.6, §17.1.
- **Trois gardes qui ne gardaient pas** : un `static_assert` tautologique (§6.3) ; un témoin logé là
  où le code qu'il prouve ne passe jamais (§18.4) ; une preuve d'herméticité verte sans mesure,
  rouge sur du code juste, et aveugle à l'arête exacte qu'elle interdit (§4.7). **« Une sonde
  aveugle au défaut qu'elle couvre », une quatrième fois dans le chantier.**
- **Une commande déclarée tenue sur un commentaire** (§25.3 n° 4).
- **Des mécanismes absents** : qui porte la coercition des méthodes du pont (§13.1), la nature d'un
  maillon de portée (§5.4), le rembobinage de `pc_` (§9.2), les fabriques de `Fun` (§10), un point
  de collecte hors exécution (§10.4 bis), la borne de l'analyseur de motifs (§11.3), l'atomicité des
  anticipations (§11.2).
- **Une prémisse fausse sous un correctif** : « `open_` est un chemin dans l'arbre » (§17.1), faux
  au-delà du plafond ; et « `html_` est sauf », vrai de la destruction, faux du détachement.
- **Des comptes faux** : neuf constantes (quatorze), cinq boucles (six), seize tâches (trente et une
  plus six), une signature J2 touchée (trois), « la seule couche sans règle » (onze).

⚠️ **Et un défaut de la revue elle-même**, déclaré en tête de son rapport : les verdicts étaient
appariés aux constats par titre exact, si bien que **19 des 67 constats n'ont jamais été
réfutés**. Avant application, **onze** constats ont été rejoués à la main contre le code, et tous
ont tenu : `point_d_insertion()` (C2), `essai()` sans `scan()` (C1), le `static_assert` compilé
(C3), l'inclusion de `url.hpp` (M2), `TzGuard` (M27), la rangée du J2 et ses cas (M7, M8), la
longueur des doubles (M14, 46 sur 2 098), et **trois des dix-neuf non réfutés** — `SourceSpan{}`
(M9), les exigences de type de `host.cpp:237` et `:267` (C6), l'ordre des membres de
`RendererCore` (M24). **Les seize autres non réfutés ont été appliqués sur la foi de leur
relecteur** : ils portent sur la cohérence interne de ce document, pas sur du code existant.

---

## 28. Ce que ce jalon ne fait pas

- Il ne peint rien : **pas une couleur, pas une image, pas une règle CSS**. Une page réelle se lit
  toujours en noir et blanc.
- Il ne charge rien : **`<script src>` est refusé**, nommément. Sur le web réel, c'est la
  quasi-totalité des scripts.
- Il ne réagit à rien : **aucun événement, aucune minuterie**. Un script s'exécute pendant
  l'analyse, une fois.
- Il n'exécute pas un `<script>` placé après `</html>` : il le **compte** (§17.5).
- Il ne ramasse pas les nœuds DOM orphelins, et il **refuse** la promesse du J2 sur ce point comme
  mal posée (§10.6).
- Il n'applique pas la sémantique du mode strict (§5.3).
- Il ne prétend rien sur la performance : **quatorze constantes sont non mesurées** et le sont dites
  (§16.1).

**Ce qu'il fait, et qui est le vrai produit** : toutes les coutures posées à vide au J2 acquièrent
un appelant de production, le sous-système cesse d'être un plan, et une page se modifie elle-même
sous les yeux de celui qui la lit.
