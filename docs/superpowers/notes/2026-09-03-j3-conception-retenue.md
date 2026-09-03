# Jalon 3 — le moteur JavaScript et son pont : la conception retenue

**Base de vérification : HEAD = `2548b3b`** (le brief annonce `b661b3a` ; celui-ci est trois
commits en arrière — `b661b3a` → `7b5b42f` → `2548b3b`). Tout ce qui suit a été relu dans le
code de cet arbre, jamais repris d'un dossier.

---

## 0. Ce que la vérification a corrigé, AVANT de choisir

Sept affirmations portantes ont été éprouvées contre `src/web/`. Trois sont fausses dans **les
trois** conceptions, et elles changent le plan.

### 0.1 ⚠️ AUCUNE des trois ne ferme la branche de rebasage d'`InputStream::compact()` — MESURÉ

Les trois l'inscrivent au tableau des orphelines fermées (n° 1 : « seuil de PRODUCTION, sans
`set_compact_at_for_tests()` » ; n° 2 : « en production pour de vrai » ; n° 3 : « une écriture
au-delà de 64 Kio consommés »). **C'est mécaniquement impossible**, et le fichier le dit
lui-même :

- `InputStream::next()` (input_stream.hpp) appelle `compact()` **après chaque octet consommé** ;
- `compact()` sort sur `if (pos_ <= compact_at_ || pos_ <= kUnconsumeMargin) return;` et ramène
  `pos_` à `kUnconsumeMargin` = 64 quand il agit ;
- donc `pos_ <= compact_at_` (64 Kio) est un **invariant au repos**, et un script ne s'exécute
  qu'après le `next()` qui a consommé le `>` de `</script>` ;
- une écriture ne touche pas `pos_`.

Le `compact()` en queue d'`insert_at()` est donc un **no-op garanti au seuil de production**.
Le commentaire d'`insert_at()` l'écrit noir sur blanc : *« Après un `next()` on a toujours
`pos_ <= max(compact_at_, kUnconsumeMargin)`, donc seul un seuil qui BAISSE entre deux écritures
fait franchir la borne. »*

**Conséquences pour le plan :**
1. cette orpheline **reste ouverte après le J3** et doit figurer dans la liste des non-fermées ;
2. la conjonction exigée par le risque n° 7 de la conception 1 —
   `compactions_for_tests() > 0` **ET** `midbuffer_insertions_for_tests() > 0` dans la même
   exécution **au seuil de production** — est **insatisfaisable**. Le cas correspondant ne doit
   pas entrer au plan ;
3. l'`assert` du théorème de stabilité reste **non exercé en production** au J3.

### 0.2 ⚠️ Le cordon `#pragma GCC poison` de la conception 3 est cassé — MESURÉ

Compilé avec les drapeaux exacts du projet (`-std=c++20 -Wall -Wextra -Wpedantic -Werror
-I src`) :

```
pur.hpp  = { #pragma once ; #pragma GCC poison NodeId HostValue Document Mutation }

#include "pur.hpp"
#include "web/dom/host.hpp"
  -> src/web/dom/node.hpp:19:8: error: attempt to use poisoned 'NodeId'
        19 | struct NodeId {
```

Le poison échoue sur la **définition** de `NodeId` dans `node.hpp` lui-même : dès qu'un en-tête
de `web/js` porte `pur.hpp`, **`web/bind` ne compile plus** — c'est-à-dire le seul module que le
cordon existe pour servir. Et la barrière est de toute façon contournée par une déclaration
anticipée, ce qui compile proprement, mesuré :

```cpp
namespace sshos::web::dom { struct NodeId; class Document; }
namespace sshos::web::js { class R { void a(dom::Document& d){ p_ = &d; } dom::Document* p_; }; };
   -> aucun diagnostic
```

Deux corrections de détail au passage : `pur.hpp` **en premier** compile proprement (`pur.hpp`
puis `<memory> <vector> <string> <unordered_map> <variant> <optional> <functional> <array>` :
zéro diagnostic), donc la règle d'ordre « en DERNIER » de la conception 3 est à l'envers de son
propre but. **Le cordon est écarté** ; il est remplacé par la preuve `-MM` du §9.2, qui est
immune à l'orthographe, à la transitivité et aux déclarations anticipées.

### 0.3 ⚠️ Les poignées EN CACHE de `TreeBuilder` se testent avec `.valid()`, pas `alive()`

**Aucune des trois conceptions ne le porte** (seul un jugement l'a trouvé). `NodeId::valid()`
est `gen != 0` (node.hpp) : il reste **vrai sur une poignée morte** tant qu'elle n'est pas
nulle. Or `TreeBuilder` garde quatre poignées hors de `open_` :

```
tree_builder.cpp:89   if (head_.valid()) { ... open_.push_back({head_, "head"}); return head_; }
tree_builder.cpp:110  if (body_.valid()) { open_.push_back({body_, "body"}); body_open_ = true; return body_; }
tree_builder.cpp:191  if (text_run_.valid()) { (void)mut_.append_data(text_run_, bytes, sp); return; }
tree_builder.cpp:193  (void)mut_.insert_before(point_d_insertion(), text_run_, dom::kNullNode);
```

`revalidate_open_elements()` n'en touche **aucune**, et `body_open_` n'est jamais remis à faux.
`insert_before()` refuse un parent mort (mutation.cpp : `if (!doc_.alive(parent) || ...) return
false;`) et le `(void)` **jette le refus**.

Page qui casse, atteignable dès le premier script :

```html
<head><script>document.firstChild.textContent="";document.write("<title>Hi</title>")</script>
```

`textContent=""` sur `<html>` détruit `<head>` (enfant direct) ; la revalidation dépile
correctement ; `pump()` reprend sur le `<title>` écrit ; `ensure_head()` voit `head_.valid()`
**vrai** sur une poignée morte, la **rempile sur `open_`** et la rend comme parent d'insertion ;
`insert_before` refuse ; le `(void)` avale. **Le contenu écrit par le script disparaît en
silence, l'arbre reste valide, `Document::title()` ne rend rien.** C'est la version J3 exacte
du « rendu faux qui se lit sans se remarquer ». **Le correctif entre au plan (§8.1).**

### 0.4 ⚠️ `property_names()`/`method_names()` rendent `{}` sur une poignée morte

`host.cpp` : `if (!doc_->alive(self)) return {};` dans les deux, avec le commentaire
« UNE POIGNÉE MORTE N'ANNONCE RIEN : c'est ce qui rend l'équivalence d'O5 VRAIE sur un nœud
détruit ». Conséquence : un verbe d'énumération qui rend `bool` (conception 2 et 3) fait de
`for (var k in noeud_detruit)` **zéro itération sans exception**, alors que `get`/`set`/`call`
lèvent tous. L'enveloppeur devient inerte pour le quatrième verbe seulement — et **O5 est
structurellement aveugle à ce trou** (son équivalence est vacuement vraie sur un mort). Le verbe
d'énumération rend donc un **statut**, pas un booléen (§3.1).

### 0.5 ⚠️ `PendingScript::src` **est écrit** — le commentaire qui dit l'inverse est faux

`tree_builder.hpp` : « `std::string src; // l'attribut src ; TOUJOURS VIDE au J2 »`. Mais
`tree_builder.cpp` le remplit :

```
:358-360   script_src_.clear();
           for (const Attribute& a : t.attrs) { if (a.name == "src") { script_src_ = a.value; break; } }
:398       pending_ = PendingScript{script_element_, script_text_, script_src_, script_offset_};
```

Le champ **a** un écrivain ; ce qui manque est le **lecteur**. Corriger la phrase avant de
s'appuyer dessus (conception 1 seule l'a vu).

### 0.6 ⚠️ Le §12 se trompe sur le MÉCANISME d'`element_by_id()`, et le vrai résidu est ailleurs

Le §12 de `docs/REPRISE-NAVIGATEUR.md` écrit « la table garde une poignée morte et `alive()` la
rejette ». **Faux** : `Mutation::destroy()` boucle sur `s.attrs` et appelle `forget_id()`, qui
**efface** l'entrée (mutation.cpp), et `tests/test_web_dom.cpp:288-291` gèle ce comportement
(un troisième élément qui réutilise l'`id` du mort **est** retrouvé).

Les deux résidus réels, tous deux atteignables au J3 :

- **(a) frère vivant, table effacée.** `<p id=x>` puis `<q id=x>` : `set_attr` fait `emplace`,
  **premier arrivé gagne**, donc `q` n'est jamais enregistré (`test_web_dom.cpp:174-175` le
  gèle). Détruire `p` **efface** l'entrée → `getElementById("x")` rend `null` alors que `q` est
  vivant et porte `id=x`. Symptôme du §12, cause inverse — **un correctif écrit contre la
  mauvaise cause ne marchera pas.**
- **(b) élément DÉTACHÉ enregistré, et c'est le plus fort.** `document.cpp` le dit lui-même :
  *« `Mutation::set_attr()` enregistre l'`id` de N'IMPORTE QUEL élément, ATTACHÉ OU NON, et ce
  lecteur ne vérifie que `alive()`, jamais l'appartenance à l'arbre. […] ÉTEINT AU J2 (aucun
  script ne s'exécute) ; atteignable au J3. »* `document.createElement('div').setAttribute(
  'id','nav')` capture la clé **définitivement** — et avec la table d'enveloppeurs FAIBLE (§4),
  le nœud reste vivant, hors arbre, injoignable, et `HtmlPage::row_of_fragment()` y défilerait.

### 0.7 Deux comptes, recomptés

```
grep -rn "ORPHELINE DÉCLARÉE" src/  | wc -l   -> 21   (tous sous src/web/)
grep -rn "ORPHELINE DÉCLARÉE" tests/ | wc -l  ->  2
```

La conception 3 annonce **17** : faux. Le §11 annonce 21 + 2 : juste. Le « 30 / 15 » du brief
compte des **entrées du §15.1** (13) plus les cinq « quatorzièmes », pas des paragraphes. **Ne
recopier aucun de ces chiffres sans le regrep.**

Et une correction de comptage à ne pas propager : `HtmlPage::layout()` a **deux** `return` au
J2, pas huit. Les huit chemins de sortie sont ceux de `HtmlParser`. Le retour neuf du J3 est le
**troisième de `layout()`**, jamais le « neuvième ».

---

## 1. La conception retenue, et ce qui est greffé

**La colonne vertébrale est la CONCEPTION 2** — « la réentrance d'abord : on conçoit à rebours
depuis le point d'insertion ».

**Pourquoi elle, et pas l'élégance apparente :**

- c'est la seule dont la thèse centrale résiste **ligne à ligne** à la vérification. `pump()`
  pose `suspended_ = true`, `in_.push_insertion_point()` puis `return` **dans cet ordre**, et le
  RAII `Marque` est détruit par le déroulement du `return` : la fenêtre `in_pump_ &&
  !insertion_points_.empty()` vaut **une instruction**, et exécuter le script depuis
  `HtmlPage::layout()` ne l'élargit pas ;
- elle a le seul appelant **non cérémoniel** de `HtmlParser::suspended()` : la branche de
  reprise en TÊTE de la boucle de `layout()`. La conception 1 refuse de la fermer, la 3 aussi ;
  la 2 la ferme **et** évite du même geste de polluer `reentry_refusals_` (vérifié : `pump()`
  incrémente le compteur à chaque appel pendant une suspension) ;
- elle est la seule à voir le piège du **redémarrage d'encodage après un script** (R7), et il
  est réel : `maybe_restart_encoding()` est en fin de corps de boucle, `restart_with()` fait
  `parser_.emplace(...)` après `mut_.clear_children(doc_.root())`, et `clear_children()` passe
  par `remove()`, qui **détache sans incrémenter `gen`** — donc les enveloppeurs du pont restent
  **valides** et pointent un arbre que plus personne ne peint ;
- elle refuse la promesse de `mutation.hpp` (« l'appelant de `destroy()` est le ramasse-miettes
  de web/bind ») avec le bon argument : *un nœud DOM est vivant parce qu'il est dans l'arbre,
  pas parce que JavaScript le pointe* ;
- et elle porte la correction de sécurité mémoire que les deux autres n'ont pas : la pile
  d'opérandes est un **`unique_ptr<Value[]>` de taille fixe**, jamais un `std::vector`, parce
  que les natifs reçoivent `const Value* argv` **pointant dans la pile** et qu'un `push_back`
  réallouant ferait pendre chaque `argv` de la trame C++ en cours.

**Ce que je prends à la CONCEPTION 1 :**

| Greffe | Pourquoi |
|---|---|
| **`ScriptReport`, en-tête FEUILLE sous `web/paint`** (au lieu d'un attribut `data-termos-js` sur le `<script>`) | Un attribut DOM est **lu par `getAttribute`** et surtout **comparé par la sérialisation canonique** des fixtures html5lib : chaque fixture à script divergerait. Même motif que `write_outcome.hpp` au J2, et sous `web/paint` parce que `rebuild()` doit le **nommer** et que `web/paint → web/bind` est interdite. |
| **`Block::built_at_report` — la CINQUIÈME clé de péremption** | Vérifié : `display_list.hpp` porte `built_at_revision`, `built_at_cols`, `built_at_first`, `built_at_last`. Sans une cinquième, un bloc `<script>` déjà bâti **ne se rebâtit jamais** et le message n'apparaît pas — le J2 a déjà payé ça deux fois (`built_at_first`, `built_at_last`). |
| La correction de `PendingScript::src` (§0.5) et celle du mécanisme d'`element_by_id` (§0.6) | Les deux vérifiées ; conception 1 seule les a vues. |
| La table `HostStatus → statut du pont` en `switch` exhaustif, avec `NoSuchProperty` = **« continue la chaîne de prototypes »**, jamais une exception | C'est la raison d'être écrite de cet énumérateur au J2. |
| `kMaxTextContentBytes` **plutôt** qu'un `Interrupt&` dans les cinq virtuelles | Ajouter le paramètre changerait la surface d'O5, donc `test_web_host.cpp` et `test_web_reentrance.cpp`, pour une borne qu'une constante donne en une ligne. Conception 3 propose la même chose. |
| Le hacheur de la table d'enveloppeurs mêle **`index` ET `gen`** | Vérifié nécessaire : `free_` est LIFO (`back()`/`pop_back()`), donc un créneau recyclé revient tout de suite. |

**Ce que je prends à la CONCEPTION 3 :**

| Greffe | Pourquoi |
|---|---|
| **La preuve `-MM` de l'herméticité** (§9.2) | Mesuré : `g++ -std=c++20 -I src -MM src/web/paint/reading_mode.cpp` rend la clôture **transitive** exacte. Immune à l'orthographe (`./`, `//`, `..`), à la transitivité et aux gabarits. C'est la seule preuve mécanique de l'herméticité, et **aucune** des trois n'en avait une valable. |
| **`_js_interdit`/`_bind_interdit` en RÈGLES, pas en paires**, + `tests/` balayé, + `common → web/*` fermé | Vérifié : `INTERDIT` ne porte que `("web/js","web/dom")` ; `("web/js","web/html")` et `("web/js","web/paint")` sont **libres**, et `parser.hpp` comme `reading_mode.hpp` incluent tous deux `web/dom/`. `scan()` ne balaie que `racine/src` : `tests/` est hors de portée, alors que la thèse entière est un énoncé sur les tests. |
| **Quatre boucles longues, pas une** : le lexeur et le compilateur doivent poller | Sans ça, un script minifié de 8 Mio est **un seul appel sans une consultation**. C'est la faute que `interrupt.hpp` a déjà corrigée sur lui-même (« c'était vrai de `layout()` et faux du fichier entier »). |
| **`kMaxNestingDepth = 256`** dans l'analyseur descendant | Deux SIGSEGV par récursion au J2, tous deux corrigés par une pile explicite ; `collect_text()` mesurée tuant le processus à 100 000 niveaux. |
| **`Mutation::kMaxDepth = 512`** — la garde de profondeur que JavaScript contourne | `TreeBuilder::kMaxProfondeur = 256` vit dans **web/html** ; `Mutation` n'a **aucune** borne. Chiffres mesurés au J2 et inscrits dans `tree_builder.hpp` : 20 000 niveaux = 200 090 012 pas = 3 423 ms, soit n²/2. 512 > 256 : **aucun comportement du J2 ne bouge**. |
| **L'oracle O6** — couverture d'opcodes et de natifs | `-Wswitch -Werror` garantit qu'un opcode a une **branche**, jamais qu'il soit **émis** ou **exécuté**. C'est la meilleure idée neuve des trois contre le défaut signature du projet, et la première qui le ferme **par construction** plutôt que par relecture. |
| **La coercition sort du pont** (jugement porté sur la conception 3, vérifié) | `to_host` ne peut pas appeler `ToString` : `ToString` d'un objet, c'est du JavaScript utilisateur, donc une récursion C++ à travers la virtuelle du pont — exactement ce que la décision 2 existe pour condamner. Voir §3.3. |

**Ce que j'écarte, et pourquoi :**

- **Le cordon `pur.hpp`** (conception 3) : mesuré cassé, §0.2.
- **`Bridge` tenant `dom::HostObject&` comme *preuve* que la couture du J2 suffisait**
  (conception 1) : je garde le `HostObject&` (il rend le pont testable contre un faux hôte,
  ce qu'une interface abstraite doit avoir pour prouver qu'elle en est une), mais **je retire
  l'affirmation**. Le protocole du J2 est suffisant pour **lire et muter**, insuffisant pour
  **récolter** — et c'est `host.cpp` qui promet la récolte. Voir §4.5.
- **Un `js::Runtime` par `HtmlPage`** (conception 3) : contredit la décision verrouillée « un
  moteur PAR FENÊTRE ». Retenu : **`js::Heap` par fenêtre** (possédé par `RendererCore`, qui
  porte `std::map<TabId, TabState> tabs_`), **objet global et `js::Vm` par document**.
- **Le rôle d'appelant de production donné à la branche de rebasage de `compact()`** : §0.1.
- **`element.attributes` au J3** (conception 1 le veut pour fermer `attr_names_for_tests`) :
  reporté au J4 avec la cascade ; le paragraphe de `document.hpp` est **corrigé**, pas retiré.

---

## 2. Les valeurs — `web/js`

**Décision : structure taguée de 16 octets. PAS de NaN-boxing.**

```cpp
// src/web/js/value.hpp -- FEUILLE : n'inclut que <cstdint>, <variant>.
namespace sshos::web::js {

enum class CellKind : uint8_t { Str, Obj, Fun, Chunk };

// AUCUNE VIRTUELLE SUR `Cell`, ET C'EST LA LEÇON MESURÉE DU J2 : une vtable
// vivante échappe à -Wunused ET à atteignabilite.py. Un `kind` + un switch
// exhaustif donne le garde du compilateur ; une vtable ne le donne pas.
class Cell {
 public:
  [[nodiscard]] CellKind kind() const { return kind_; }
 protected:
  explicit Cell(CellKind k) : kind_(k) {}
 private:
  friend class Heap;
  CellKind kind_;
  bool     marked_ = false;
  uint32_t bytes_  = 0;        // ce que CETTE cellule impute au plafond
  Cell*    next_   = nullptr;  // liste intrusive de TOUT l'alloué
};

class Str; class Obj; class Fun;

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

  [[nodiscard]] constexpr Type type() const { return t_; }
  [[nodiscard]] constexpr bool is_undefined() const { return t_ == Type::Undefined; }
  [[nodiscard]] constexpr bool is_null()      const { return t_ == Type::Null; }
  [[nodiscard]] constexpr bool is_number()    const { return t_ == Type::Number; }
  [[nodiscard]] constexpr bool is_string()    const { return t_ == Type::String; }
  [[nodiscard]] constexpr bool is_object()    const { return t_ == Type::Object; }
  [[nodiscard]] constexpr bool is_callable()  const { return t_ == Type::Function; }

  // PRÉCONDITIONS, PAS DE VÉRIFICATION : l'appelant vient de lire type().
  [[nodiscard]] bool   as_bool()   const;
  [[nodiscard]] double as_number() const;
  [[nodiscard]] Str*   as_str()    const;
  [[nodiscard]] Obj*   as_obj()    const;
  [[nodiscard]] Fun*   as_fun()    const;

  // LE SEUL POINT QUE LE MARQUEUR LIT. nullptr sur une valeur immédiate.
  [[nodiscard]] Cell* cell() const;

  // === ET == DE JS NE SONT PAS CEUX DE C++ : on n'offre pas le piège.
  bool operator==(const Value&) const = delete;
 private:
  Type t_ = Type::Undefined;
  union { bool b_; double d_; Cell* c_; };
};

[[nodiscard]] bool   strict_equals(const Value& a, const Value& b);   // ===
[[nodiscard]] bool   to_boolean(const Value& v);                      // ne peut pas lever
[[nodiscard]] int32_t  to_int32(double d);
[[nodiscard]] uint32_t to_uint32(double d);
// ⚠️ IL N'EXISTE PAS DE `to_number(const Value&)` NI DE `to_string(const Value&)`
// LIBRES. ToPrimitive peut appeler du JavaScript (valueOf/toString définis en
// JS) : une fonction libre qui pourrait le faire recréerait la récursion C++
// que la machine à pile existe pour supprimer. Ce sont des OPCODES. Voir §5.4.
}  // namespace sshos::web::js
```

**Pourquoi PAS le NaN-boxing** — trois raisons, dans l'ordre de poids :

1. **Le garde du compilateur.** `common/overloaded.hpp` se décrit lui-même comme « LE GARDE
   PERMANENT DU PROJET » et ferme « la famille de défaut la plus coûteuse de ce projet […]
   vingt-quatre fois ». Un mot de 64 bits bit-triché n'offre **aucune** exhaustivité : ajouter
   un septième genre de valeur au J4 ne casserait rien, ça produirait un silence.
2. **ASan/UBSan tournent sur les 1 854 cas Debug.** Le NaN-boxing vit d'allers-retours
   pointeur↔double ; écrit proprement ce n'est pas de l'UB, mais c'est du code qu'on ne défend
   pas en revue sans un banc.
3. **Le gain est de 8 octets par case** sur une pile bornée à `kMaxStack` = 64 Ki, soit
   512 Kio, contre un `RLIMIT_AS` de 2 Gio. Le gain ne paie pas le garde perdu.

**L'échappatoire reste ouverte, et c'est la seule chose qui rend le choix réversible :** la
représentation ne fuit **jamais** hors de `value.hpp`. Aucun `std::get<>` ni accès à `union`
ailleurs. Le jour où le banc dit que le boxage coûte, la réécriture touche `value.hpp` et le
corps de `vm.cpp`, rien d'autre.

⚠️ **AUCUN `static_assert(sizeof(Value) == 16)`.** Figer un `sizeof` dans un contrat est le test
complaisant que le §16.3 interdit, et l'équivalence déclarée M17 (`<=` vs `<` sur le seuil de
compaction) en est le précédent. C'est le banc qui l'imprime, protocole de `kMaxFileBytes` :
**dix passes, minimum ET maximum rapportés SÉPARÉMENT**.

### 2.1 Les chaînes — UTF-16, en un seul bloc, internement à DEUX ÉTAGES

```cpp
// src/web/js/string.hpp
class Str final : public Cell {
 public:
  [[nodiscard]] size_t length() const { return len_; }   // UNITÉS UTF-16
  [[nodiscard]] const char16_t* data() const;            // juste après l'en-tête
  [[nodiscard]] char16_t at(size_t i) const;             // précondition i < len_
  [[nodiscard]] uint32_t hash() const { return hash_; }
  [[nodiscard]] bool interned() const { return interned_; }

  // ⚠️ À MESURER AU J3, protocole de kMaxFileBytes. Publique pour qu'un cas
  // construise une charge EXACTEMENT à la limite.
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

`'é'.length === 1` et une paire de substitution vaut 2 : **vrai par construction**, `length()`
compte des unités UTF-16 et rien d'autre. La décision 4 est tenue mécaniquement.

**Internement à deux étages, et la raison de chaque étage :**

```cpp
[[nodiscard]] Str* Heap::intern(std::u16string_view s);      // NOMS de propriétés
[[nodiscard]] Str* Heap::new_string(std::u16string_view s);  // CONTENU
```

- **Les noms LITTÉRAUX sont internés** — ceux qui viennent du bytecode (`o.foo`, `var x`). La
  comparaison de clés devient une comparaison de **pointeurs** ; c'est le chemin chaud (`web/bind`
  compare chaque accès contre `nodeName`, `firstChild`, `appendChild`, `write`…). Bornés par la
  taille de la source, elle-même bornée par `Loader::kMaxFileBytes`.
- **Les clés CALCULÉES ne le sont JAMAIS** (`o[s]`) : recherche par `std::u16string_view`. Sans
  cette séparation, `for (var i=0;i<1e6;i++) o[String(i)]=1;` fait grossir une table dans un tas
  plafonné — la pire fuite possible. Cas : `web_js_a_million_computed_keys_never_grow_the_name_table`.
- **La table d'internement est FAIBLE**, purgée au balayage comme la table d'enveloppeurs.
- Le **contenu** (`s += "x"` en boucle) n'est jamais interné : cellules ordinaires, ramassées.

**Les substituts ISOLÉS sont des valeurs LÉGALES dans la VM** (`'\uD800'` est une chaîne d'une
unité) ; c'est **à la frontière** qu'ils deviennent U+FFFD (§3.4).

### 2.2 Les tables, et le garde `_GLOBAL__sub_I_`

```cpp
// src/web/js/opcode.hpp
enum class Op : uint8_t { /* ... */ kCount };
struct OpInfo { std::string_view nom; uint8_t operandes; int8_t delta_pile; };

// ⚠️ `inline constexpr`, JAMAIS un std::vector ni un unordered_map à portée de
// fichier : tout src/**/*.cpp entre dans sshos_core (CMakeLists.txt :
// file(GLOB_RECURSE CORE_SOURCES ... src/*.cpp)), donc DANS LE DÉMON, et un
// ctor global s'exécuterait au DÉMARRAGE DU BUREAU.
inline constexpr std::array<OpInfo, static_cast<size_t>(Op::kCount)> kOpInfo = {{ /* ... */ }};
static_assert(kOpInfo.size() == static_cast<size_t>(Op::kCount),
              "un opcode neuf sans sa ligne de table NE COMPILE PAS");
```

Le `switch (op)` de la boucle de répartition est **exhaustif sur `Op`** : `-Wswitch -Werror`
refuse un opcode neuf sans consommateur. C'est le même garde que `HtmlParser::pump()` sur
`TreeBuilder::Action`, et il a déjà prouvé qu'il mordait (parser.cpp : « c'est lui qui a obligé
cette tâche à écrire la branche ci-dessous »).

Vérification, à mettre au rapport de tâche :
```
nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep -E 'js|bind'   # -> vide
```

---

## 3. Le pont — comment un objet JS représente un nœud DOM

**Le mécanisme : `web/js` DÉCLARE SA PROPRE interface étrangère ; il n'emprunte pas celle de
`web/dom`.** C'est le point que le J2 a laissé ambigu — `host.hpp` dit de `HostObject` qu'il est
« l'interface abstraite qu'un futur pont implémenterait », mais `web/js` **ne peut pas la
nommer** (`("web/js","web/dom")` est déjà dans `INTERDIT`, vérifié). **Deux interfaces
abstraites se font donc face, et `web/bind` est le seul endroit où elles se touchent.**

### 3.1 La moitié « moteur » — `src/web/js/foreign.hpp`

```cpp
// src/web/js/foreign.hpp -- web/js n'inclut RIEN de web/ sauf interrupt.hpp.
namespace sshos::web::js {

class Vm; class Str; class Value;

// ⚠️ 64 BITS OPAQUES, ET C'EST LA RÉPONSE À LA QUESTION DU JALON. `web/js` ne
// les interprète JAMAIS : il les range dans un Obj de forme étrangère et les
// rend tels quels au liant. Que dom::NodeId fasse exactement 64 bits (deux
// uint32_t, node.hpp) est un fait de web/bind, PAS de web/js.
// Un void* aurait marché et aurait été PIRE : un pointeur périmé n'est pas
// détectable, une poignée {index, gen} l'est.
struct ForeignRef {
  uint64_t bits = 0;
  [[nodiscard]] constexpr bool valid() const { return bits != 0; }
  bool operator==(const ForeignRef&) const = default;
};

// ⚠️ SIX VALEURS, MIROIR EXACT DE dom::HostStatus, ET LA CORRESPONDANCE EST
// ÉCRITE UNE FOIS, DANS web/bind, PAR UN switch -Wswitch -Werror. Ajouter une
// valeur d'un côté ne compile plus de l'autre.
enum class ForeignStatus : uint8_t {
  Ok,
  NoSuchProperty,  // inconnu ICI -> CONTINUE la chaîne de prototypes. Jamais rendue au script.
  NotWritable,     // ES5.1 non strict : affectation IGNORÉE, aucune exception
  Stale,           // poignée morte  -> TypeError
  WrongType,       // arité / type   -> TypeError
  Throws,          // exception DOM  -> Error
};

class Foreign {
 public:
  virtual ~Foreign() = default;

  // NON-const, LES TROIS PREMIÈRES : `get` ALLOUE (elle fabrique l'enveloppe
  // du nœud que firstChild rend). Une const ici mentirait.
  [[nodiscard]] virtual ForeignStatus get(Vm& vm, ForeignRef self, Str* nom, Value& out) = 0;
  [[nodiscard]] virtual ForeignStatus set(Vm& vm, ForeignRef self, Str* nom, Value v) = 0;
  [[nodiscard]] virtual ForeignStatus call(Vm& vm, ForeignRef self, Str* nom,
                                           const Value* argv, size_t argc, Value& out) = 0;

  // ⚠️ IL REND UN STATUT, PAS UN bool, ET C'EST LE §0.4 : property_names() et
  // method_names() rendent `{}` sur une poignée morte (host.cpp), donc un bool
  // ferait de `for (var k in noeud_detruit)` ZÉRO ITÉRATION SANS EXCEPTION --
  // le seul des quatre verbes à devenir inerte au lieu de lever. Et l'oracle O5
  // est structurellement aveugle à ce trou : son équivalence est VACUEMENT
  // vraie sur un mort.
  //
  // DEUX VECTEURS, PAS UN, ET C'EST host.cpp QUI LE DÉCIDE : `get` rend
  // NoSuchProperty sur "appendChild" et `call` rend NoSuchProperty sur
  // "nodeType". Un vecteur unique rendrait l'oracle O7 faux sur CHAQUE nom.
  [[nodiscard]] virtual ForeignStatus enumerate(ForeignRef self,
                                                std::vector<Str*>& proprietes,
                                                std::vector<Str*>& methodes) = 0;

  // LE MESSAGE DE LA DERNIÈRE ISSUE non-Ok. Valide jusqu'au prochain appel.
  // Jamais vide sur Stale, WrongType ou Throws.
  [[nodiscard]] virtual std::u16string_view last_error() const = 0;

  [[nodiscard]] virtual std::string_view class_name() const = 0;   // messages d'exception
};
}  // namespace sshos::web::js
```

⚠️ **CES SIX VIRTUELLES ONT L'ANGLE MORT QUE LE J2 A MESURÉ**, et il faut l'écrire maintenant
sinon le J4 relira le delta de travers. Le §11 du dossier dit que `atteignabilite.py` **nomme**
aujourd'hui les cinq virtuelles de `DomHost` — non pas malgré la vtable, mais **parce que** la
vtable est morte et que `--gc-sections` la jette. **Au J3, `web/bind` construit un `DomHost` :
la vtable devient vivante, et les cinq virtuelles DISPARAÎTRONT de la sortie de l'outil.** Une
ligne qui disparaît de cette sortie n'est **pas** une preuve d'appelant. Ici elle en est une,
mais pour une raison qui doit être écrite au rapport.

Le filet des six virtuelles de `Foreign` est donc un oracle d'**équivalence**, frère d'O5 :
**O7**, dans `tests/test_web_bind.cpp`, contre un **faux hôte** (possible parce que `DomBridge`
ne prend qu'un `dom::HostObject&`, donc se construit sans `Document`). O7 doit porter un
**témoin de poignée morte explicite**, sinon il hérite de la vacuité d'O5.

`Obj` porte le couple, et l'ordre de résolution d'un `get` est fixe :

```cpp
// src/web/js/object.hpp
class Obj final : public Cell {
 public:
  [[nodiscard]] bool get_own(Str* cle, Value& out) const;   // clé INTERNÉE
  [[nodiscard]] bool set_own(Heap& h, Str* cle, Value v);   // faux = kMaxOwnProperties
  [[nodiscard]] bool delete_own(Str* cle);
  [[nodiscard]] size_t own_count() const;
  [[nodiscard]] Str*  own_key_at(size_t i) const;           // ORDRE D'INSERTION (for..in)
  [[nodiscard]] Obj*  prototype() const;
  void set_prototype(Obj* p);
  [[nodiscard]] Foreign*   foreign_class() const;           // nullptr = objet ordinaire
  [[nodiscard]] ForeignRef foreign_payload() const;
  static constexpr size_t kMaxOwnProperties = 1u << 20;
};
```

**Ordre de résolution :** propriétés propres → `foreign_class()->get()` → si `NoSuchProperty`,
chaîne de prototypes → `undefined`. C'est **exactement** ce pour quoi `HostStatus::NoSuchProperty`
a été créé au J2 (« sans elle l'interprète ne peut pas remonter une chaîne de prototypes et `in`
ne marche pas ») : elle veut dire **continue**, et n'est **jamais** rendue au script.

### 3.2 La moitié « liant » — `src/web/bind/`

```cpp
// src/web/bind/dom_bridge.hpp -- LE SEUL FICHIER DU DÉPÔT QUI INCLUE À LA FOIS
// web/js ET web/dom. Il n'inclut NI web/html, NI web/paint, NI web/renderer,
// NI daemon, et de web/engine seulement interrupt.hpp.
#include "web/dom/host.hpp"          // HostObject, HostValue, HostStatus
#include "web/dom/node.hpp"          // NodeId
#include "web/js/heap.hpp"
#include "web/js/foreign.hpp"

namespace sshos::web::bind {

class DomBridge final : public js::Foreign, public js::RootSource, public js::WeakHolder {
 public:
  // ⚠️ `dom::HostObject&`, PAS `dom::DomHost&`, ET DEUX RAISONS, PAS UNE :
  //  (a) la répartition est DYNAMIQUE, donc la vtable de DomHost est vivante --
  //      c'est ce que le §11 annonce mot pour mot ;
  //  (b) le pont se teste contre un FAUX hôte, sans Document : `HostObject`
  //      gagne enfin une SECONDE implémentation, ce qu'une interface abstraite
  //      doit avoir pour prouver qu'elle en est une.
  // ⚠️ ET CE N'EST PAS UNE PREUVE QUE LA COUTURE DU J2 SUFFISAIT. Elle suffit
  // pour LIRE et MUTER ; elle ne suffit PAS pour RÉCOLTER (§4.5).
  DomBridge(js::Heap& tas, dom::HostObject& hote, dom::NodeId noeud_document);
  ~DomBridge() override;                       // se DÉSINSCRIT du tas de la fenêtre
  DomBridge(const DomBridge&) = delete;
  DomBridge& operator=(const DomBridge&) = delete;

  [[nodiscard]] js::ForeignStatus get(js::Vm&, js::ForeignRef, js::Str*, js::Value&) override;
  [[nodiscard]] js::ForeignStatus set(js::Vm&, js::ForeignRef, js::Str*, js::Value) override;
  [[nodiscard]] js::ForeignStatus call(js::Vm&, js::ForeignRef, js::Str*,
                                       const js::Value*, size_t, js::Value&) override;
  [[nodiscard]] js::ForeignStatus enumerate(js::ForeignRef, std::vector<js::Str*>&,
                                            std::vector<js::Str*>&) override;
  [[nodiscard]] std::u16string_view last_error() const override;
  [[nodiscard]] std::string_view class_name() const override { return "Node"; }

  // L'IDENTITÉ. `document.body === document.body` doit être VRAI : sans
  // internement, deux lectures rendraient deux objets et toute page qui compare
  // des nœuds -- le motif le plus courant du DOM -- partirait en silence.
  // Rend nullptr si le tas est au plafond ; l'appelant DOIT le propager.
  [[nodiscard]] js::Obj* wrapper_for(dom::NodeId n);
  [[nodiscard]] size_t wrappers_for_tests() const;

  // js::RootSource -- LES RACINES PERSISTANTES DU PONT (§4.3). Elles existent
  // dès le J3 : node_proto_, doc_proto_ et les atomes mis en cache.
  void trace_roots(js::Tracer& t) override;
  // js::WeakHolder -- APRÈS le marquage, AVANT le balayage.
  void drop_unmarked() override;

  // LES DEUX MOITIÉS DE LA POIGNÉE : `static`, PURES, TESTÉES PAR ALLER-RETOUR
  // SUR UN NodeId FUZZÉ.
  // ⚠️ kNullNode -> bits == 0, donc ForeignRef::valid() et NodeId::valid()
  // disent la même chose SUR LES POIGNÉES QUE LE PONT PRODUIT. Elles ne le
  // disent PAS sur un NodeId{5,0} fabriqué à la main : pack le rend non nul.
  // La forme sûre est donc `unpack(r).valid()`, jamais `r.valid()`.
  static_assert(sizeof(dom::NodeId) == 8);
  [[nodiscard]] static constexpr js::ForeignRef pack(dom::NodeId n) {
    return js::ForeignRef{(static_cast<uint64_t>(n.index) << 32) |
                           static_cast<uint64_t>(n.gen)};
  }
  [[nodiscard]] static constexpr dom::NodeId unpack(js::ForeignRef r) {
    return dom::NodeId{static_cast<uint32_t>(r.bits >> 32),
                       static_cast<uint32_t>(r.bits & 0xFFFFFFFFu)};
  }

 private:
  js::Heap&        tas_;          // <- CELUI DE LA FENÊTRE, partagé entre onglets
  dom::HostObject& hote_;         // <- LA BASE ABSTRAITE
  dom::NodeId      doc_;
  // ⚠️ RACINES FORTES, TRACÉES PAR trace_roots(). Le J2 a payé deux fois pour
  // apprendre qu'un état de reprise sans propriétaire meurt sous son sujet.
  js::Obj* node_proto_ = nullptr;
  js::Obj* doc_proto_  = nullptr;
  std::vector<js::Str*> atomes_;  // "nodeName", "firstChild", ... mis en cache
  // ⚠️ FAIBLE, ET LA CLÉ EST LA POIGNÉE EMPAQUETÉE, `gen` COMPRIS. C'est la
  // ligne la plus dangereuse du module : avec `index` seul, un créneau d'arène
  // recyclé rendrait l'ANCIEN enveloppeur au NOUVEAU nœud, et chaque lecture
  // serait plausible et fausse. `Document::free_` est LIFO (back/pop_back,
  // mutation.cpp) : le recyclage est immédiat, pas hypothétique.
  std::unordered_map<uint64_t, js::Obj*> enveloppeurs_;
  std::u16string erreur_;
};
}  // namespace sshos::web::bind
```

**La table de traduction `HostStatus → ForeignStatus`** — `switch` exhaustif, `-Wswitch -Werror`,
écrite **une fois**, dans `src/web/bind/convert.cpp` :

| `dom::HostStatus` | `js::ForeignStatus` | Ce que le VM en fait |
|---|---|---|
| `Ok` | `Ok` | valeur posée |
| `NoSuchProperty` | `NoSuchProperty` | **remonte la chaîne de prototypes**, puis `undefined` |
| `NotWritable` | `NotWritable` | ES5.1 non strict : affectation ignorée, **aucune exception** |
| `StaleHandle` | `Stale` | `TypeError: nœud détruit` |
| `WrongType` | `WrongType` | `TypeError: argument invalide pour <nom>` |
| `Throws` | `Throws` | `Error: <nom> a échoué` (quota, `kMaxNodes`, hiérarchie) |

⚠️ **DEUX TABLES, PAS UNE, ET LE SENS `set` DOIT ÊTRE TRANCHÉ.** `DomHost::set_property` rend
`NoSuchProperty` pour **tout** nom hors liste (host.cpp) : `body.foo = 1` tombe droit dedans. En
lecture, `NoSuchProperty` veut dire « continue ». En écriture, il n'a **pas** de sens naturel.
**Décision retenue au J3 : les propriétés d'expansion sur un enveloppeur de nœud sont
INTERDITES** — `DomBridge::set` sur un nom inconnu rend
`Throws` avec `last_error() == u"propriété inconnue sur Node : les propriétés d'expansion
n'existent pas au jalon 3"`. Raison, et c'est structurel : **la table d'enveloppeurs est FAIBLE**
(§4.2), donc un expando posé sur un enveloppeur que plus aucune variable JS ne tient
**s'évaporerait au premier balayage** — `n.deja_vu = true; n = null; /* GC */
document.firstChild.deja_vu` rendrait `undefined` sur un nœud parfaitement vivant, sans
exception, sans journal, sans rangée. C'est exactement la classe de défaut que ce projet a
décidé de ne jamais tolérer. Un manque **se déclare**, il ne se tait pas. Le jour où les
expansions sont voulues (J7, où `node._handlers` devient obligatoire), la rétention forte
conditionnelle s'écrit **avec** son producteur.

### 3.3 ⚠️ La conversion `js::Value ↔ dom::HostValue`, et la coercition qui N'EST PAS dans le pont

```cpp
// src/web/bind/convert.hpp
// LE VARIANT DU J2 -> LA VALEUR DU J3. Visiteur écrit avec `sshos::overloaded`
// (common/overloaded.hpp, RÉUTILISÉ -- jamais recopié), SANS `default` ni
// `auto&&` : une alternative de plus dans HostValue NE COMPILE PLUS.
// ⚠️ IL REND UN STATUT, comme son jumeau : wrapper_for() peut rendre nullptr au
// plafond du tas, et `Value::object()` promet JAMAIS nullptr. Sans ce canal, un
// firstChild rendrait `undefined` sous pression mémoire -- un DOM plausible et
// faux -- ou poserait une cellule nulle que le marqueur déréférencerait.
[[nodiscard]] js::ForeignStatus from_host_value(DomBridge& b, const dom::HostValue& hv,
                                                js::Value& out);

// ⚠️ TOTAL, SANS EFFET DE BORD, ET IL N'APPELLE JAMAIS DE JAVASCRIPT.
// Un Obj qui n'est PAS une enveloppe de nœud -> WrongType. POINT.
[[nodiscard]] js::ForeignStatus to_host_value(DomBridge& b, const js::Value& v,
                                              dom::HostValue& out);

[[nodiscard]] js::ForeignStatus map_status(dom::HostStatus s);   // switch -Wswitch
```

**Pourquoi la coercition sort du pont, et c'est un vrai morceau de travail du jalon.** Deux
contraintes se heurtent :

- `host.cpp` **exige des `std::string`** : `call_method("write")` fait
  `if (args.size() != 1 || as_string(args[0]) == nullptr) return WrongType;` — idem pour
  `setAttribute`, `getAttribute`, `createElement`. Donc `document.write(42)` et
  `setAttribute("a", 1)` **lèvent** si le pont fait un miroir 1:1.
- Mais `ToString` d'un **objet**, en ES5.1, **c'est du JavaScript utilisateur** (`toString` /
  `valueOf`). Si `to_host_value` l'appelait, on aurait une récursion C++ à travers la virtuelle
  du pont — un `Vm::run` imbriqué, `Interrupt` inconsultable pendant toute sa durée, imbrication
  non bornée. C'est **exactement** la porte que la décision 2 existe pour condamner, et le
  dépôt a déjà deux SIGSEGV par récursion.

**Résolution : la coercition est un OPCODE, pas un helper.** Le gestionnaire de `CallMethod`
coerce ses arguments **avant** d'appeler le pont, en poussant une trame et en rendant
`Step::Pushed` autant de fois qu'il faut, avec un **curseur d'argument** dans la trame pour que
la ré-exécution de l'instruction ne rejoue pas un `toString` déjà exécuté.

```cpp
// src/web/js/vm.hpp
enum class Step : uint8_t { Next, Pushed, Returned, Threw, Interrupted };
// Un gestionnaire d'opcode qui doit appeler du JS NE RÉCURSE PAS : il pousse une
// trame et rend Step::Pushed. La boucle réexécute LA MÊME instruction au retour
// du callee, et `Frame::arg_cursor` dit combien d'arguments sont déjà coercés.
// push_frame() est PRIVÉE. Vérifiable : grep -rn "push_frame" src/ -> vm.cpp seul.
```

**Cas d'ouverture obligatoire du jalon**, et il n'est pas décoratif :
```js
document.write({ toString: function () { document.write("<i>a"); return "<b>b"; } });
```
Les deux écritures, dans l'ordre, **sans une seule trame C++ de plus**.

### 3.4 Le codec de frontière — feuille, pur, fuzzable seul

```cpp
// src/web/bind/text.hpp -- n'inclut que common/utf8.hpp.
// LA FRONTIÈRE DE LA DÉCISION 4. Ici, et nulle part ailleurs.
// ⚠️ UNE DEMI-PAIRE DE SUBSTITUTION ISOLÉE ("\uD800") DEVIENT U+FFFD. Sans
// cette règle, document.write injecterait de l'UTF-8 invalide dans InputStream,
// dont les 77 états supposent un flux DÉJÀ décodé et valide -- et
// common/utf8.hpp refuse déjà [D800,DFFF] à l'encodage, pour les deux moitiés
// du même codec. Deux codecs qui divergent sur ce qu'est un scalaire valide est
// le défaut que common/utf8.hpp existe pour avoir fermé une fois.
[[nodiscard]] std::u16string to_utf16(std::string_view utf8);
[[nodiscard]] std::string    to_utf8(std::u16string_view s);
```
Cas : `web_bind_a_lone_surrogate_reaches_the_dom_as_fffd`.

### 3.5 La surface que `web/engine` voit — et elle ne nomme ni `web/js` ni l'analyseur

```cpp
// src/web/bind/bindings.hpp
namespace sshos::web::bind {

// TERNAIRE... QUATERNAIRE, COMME `WriteOutcome` EST TERNAIRE, ET POUR LA MÊME
// RAISON : « ça a raté » et « on m'a coupé » n'ont pas la même suite chez
// l'appelant. Un bool ferait reprendre l'analyse sur un script coupé au milieu
// de ses écritures.
struct ScriptOutcome {
  enum class Kind : uint8_t {
    Completed,    // allé au bout, aucune exception non rattrapée
    Threw,        // exception non rattrapée   -> rangée visible
    Interrupted,  // Interrupt::stopped()      -> REPRENABLE. NE PAS reprendre l'analyse.
    Aborted,      // tas plein, pile pleine, script > kMaxScriptBytes -> NON reprenable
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
  // ⚠️ `js::Heap&` EST CELUI DE LA FENÊTRE (décision verrouillée « un moteur
  // par FENÊTRE, N onglets dedans ») ; l'objet global et le js::Vm sont
  // construits ICI, UN PAR DOCUMENT -- sinon `var x` d'un onglet serait visible
  // de l'autre, et ES5.1 sans Proxy ne sait pas exprimer cette frontière.
  PageBindings(js::Heap& tas_fenetre, dom::Document& doc, dom::DomHost::WriteHook write);
  ~PageBindings();
  PageBindings(const PageBindings&) = delete;
  PageBindings& operator=(const PageBindings&) = delete;

  // COMPILE ET EXÉCUTE le corps d'un <script>.
  //
  // ⚠️ `std::string_view utf8` + `dom::NodeId element`, JAMAIS
  // `const html::PendingScript&`. LE J2 ANNONCE TROIS FOIS LA SIGNATURE
  // `bind::run_script(host_, parser_.pending_script())` (tree_builder.hpp,
  // parser.hpp, html_page.cpp) : ELLE NE PEUT PAS S'ÉCRIRE. `PendingScript` est
  // un type de web/html, et le nommer creuse `web/bind -> web/html`, la seule
  // arête neuve qui garantisse que le pont ne pilote pas l'analyseur. C'est
  // HtmlPage (web/engine, qui voit les deux) qui déballe.
  // Conséquence heureuse : `PendingScript::element` gagne son lecteur dans
  // web/engine (la rangée de diagnostic), et le pont reste libre de toute
  // préoccupation de présentation.
  [[nodiscard]] ScriptOutcome run_script(std::string_view utf8, std::string_view src_attr,
                                         dom::NodeId element, Interrupt& in);

  // REPREND un script laissé par Interrupted, À L'INSTRUCTION EXACTE.
  // ⚠️ Ne recompile pas et ne rejoue AUCUNE mutation déjà faite.
  [[nodiscard]] ScriptOutcome continue_script(Interrupt& in);
  [[nodiscard]] bool script_in_flight() const;
  void abandon();                                  // navigation, redémarrage d'encodage

  // LE JOURNAL DE console.log, BORNÉ ET VIDÉ À LA LECTURE.
  // ⚠️ web/engine ne PEUT PAS journaliser : la boucle de couches.py interdit
  // ("web/engine", "daemon"), et l'exemption nommée ne couvre que web/renderer.
  // La chaîne est donc : anneau UTF-16 borné ici -> take_log -> une virtuelle
  // sur Page -> RendererCore écrit au Journal. La virtuelle évite un
  // dynamic_cast<HtmlPage*> en production, exactement le raisonnement qui a
  // rendu row_of_fragment() virtuelle au J2.
  [[nodiscard]] size_t take_log(std::vector<std::string>& out_utf8);
  static constexpr size_t kMaxLogLines = 256;       // anneau : la 257e chasse la 1re
  static constexpr size_t kMaxLogLineBytes = 4096;  // tronqué avec « … »
  [[nodiscard]] size_t log_dropped_for_tests() const;

  // LA BORNE DE COMPILATION. Un <script> plus gros est refusé avec un
  // diagnostic NOMMÉ, jamais compilé à moitié : la compilation n'est pas
  // reprenable (§6.3), donc son coût est borné À L'ENTRÉE. À MESURER au J3.
  static constexpr size_t kMaxScriptBytes = 1u << 20;

 private:
  dom::DomHost host_;    // <- LE CONSTRUCTEUR DE PRODUCTION DE DomHost
  js::Vm       vm_;      // un par document
  DomBridge    pont_;
};
}  // namespace sshos::web::bind
```

**Ce que `document.write` demande au pont : RIEN.** `DomBridge::call` route `"write"` vers
`hote_.call_method(self, "write", args, out)` comme n'importe quelle autre méthode ; c'est
`DomHost` qui appelle `write_`, et c'est `HtmlPage` qui a posé ce crochet. **Le pont n'a aucun
cas particulier pour `document.write`** — c'est la preuve que la couture du J2 était la bonne
sur ce point-là.

### 3.6 L'élargissement de `DomHost` — trois verbes, chacun avec sa raison

`DomHost::property_names()` rend aujourd'hui la **même** liste pour tous les genres :
`{nodeType, nodeName, parentNode, firstChild, nextSibling, textContent}`. `method_names()` rend
`{appendChild, removeChild, createElement, write}` pour Document et
`{getAttribute, setAttribute, appendChild, removeChild}` pour Element (vérifié, host.cpp).

| Ajout | Verbe DOM sous-jacent | Raison |
|---|---|---|
| propriétés `body`, `head` sur Document | `Document::body()` / `head()` | **Sans `body`, le critère du jalon est inatteignable** : le script minimal est `document.body.appendChild(document.createElement('p'))`. 2ᵉ appelant de production de `head()`. |
| méthode `getElementById(id)` sur Document | `Document::element_by_id()` | 2ᵉ appelant de production, **et c'est lui qui rend atteignables les deux résidus du §0.6** — le J3 est le jalon où ce défaut doit être trouvé, pas caché. |
| méthode `insertBefore(neuf, ref)` sur Element/Document | `Mutation::insert_before(p, c, before != kNullNode)` | Ferme l'orpheline n° 7 du §15.1, qui est une **VALEUR** sans producteur. ⚠️ **Le plus faible des trois, et je le dis** : si l'implémenteur doit couper une ligne du J3, c'est celle-là. |

⚠️ **Les deux tables ET les trois verbes s'étendent ENSEMBLE, sinon O5 casse** — et O5 reste le
bon filet. Le fuzzeur d'O5 les couvre sans qu'on touche à sa graine.

**Ce que le pont ajoute PAR-DESSUS `DomHost`, et qu'il faut déclarer** : `document.currentScript`,
`console`, `window` (= le global). Ces noms ne sont **pas** annoncés par
`DomHost::property_names()`, donc **O5 ne les couvre pas**. O7 doit mesurer la **conjonction** —
pour tout nom de l'**union** des tables annoncées, le verbe correspondant répond `Ok` ; pour un
nom tiré d'une graine écrite en dur et **hors** de l'union, `NoSuchProperty` — et non les deux
tables séparément. C'est la leçon du J2 : *une statistique de garde doit mesurer la CONJONCTION
que le nom du cas promet.*

---

## 4. Ramasse-miettes et poignées

**Marquage-balayage précis, monde arrêté, et UN SEUL POINT DE COLLECTE dans tout le programme.**

```cpp
// src/web/js/heap.hpp
namespace sshos::web::js {

class Tracer {
 public:
  void trace(Cell* c);          // no-op sur nullptr ; empile si non marquée
  void trace(const Value& v);   // -> trace(v.cell())
 private:
  friend class Heap;
  // ⚠️ PILE EXPLICITE, JAMAIS LA RÉCURSION. Deux SIGSEGV par récursion au J2
  // (collect_text et gather), tous deux corrigés par une pile explicite ;
  // collect_text mesurée tuant le processus à 100 000 niveaux (-O2), 60 000
  // survivant. Un graphe JS profond de 100 000 se fabrique en une ligne :
  //   var o={}; var p=o; for(var i=0;i<1e5;i++){p.n={}; p=p.n;}
  std::vector<Cell*> gris_;
};

// LES RACINES QUI VIENNENT D'AILLEURS QUE DE LA VM.
class RootSource {
 public:
  virtual ~RootSource() = default;
  virtual void trace_roots(Tracer& t) = 0;    // PHASE 1
};

// LES TABLES FAIBLES.
class WeakHolder {
 public:
  virtual ~WeakHolder() = default;
  // ⚠️ APPELÉE APRÈS LE MARQUAGE, AVANT LE BALAYAGE, ET L'ORDRE N'EST PAS
  // COMMUTATIF : avant le marquage elle libérerait des objets vivants, après le
  // balayage elle lirait des cellules déjà libérées.
  virtual void drop_unmarked() = 0;           // PHASE 2
};

class Heap {
 public:
  explicit Heap(size_t max_bytes = kHardBytes);
  ~Heap();

  [[nodiscard]] Str* new_string(std::u16string_view s);   // nullptr = plafond
  [[nodiscard]] Str* intern(std::u16string_view s);
  [[nodiscard]] Obj* new_object(Obj* prototype);
  [[nodiscard]] Obj* new_foreign(Foreign* c, ForeignRef payload, Obj* prototype);
  [[nodiscard]] Fun* new_function(Chunk* ch, uint32_t entree, Obj* fermeture);
  [[nodiscard]] Chunk* new_chunk();

  // ⚠️ LA COMPTABILITÉ N'EST PAS SEULEMENT CELLE DES CELLULES. Les conteneurs
  // C++ derrière Obj (la table de propriétés) et Chunk (le bytecode) vivent
  // HORS du tas JS et échapperaient au plafond -- puis RLIMIT_AS les tuerait,
  // et avec oom_score_adj = +500 c'est le MOTEUR qui meurt. Tout ce qui grossit
  // charge ici.
  [[nodiscard]] bool charge(size_t octets);
  void decharge(size_t octets);

  void add_root_source(RootSource* s);   void remove_root_source(RootSource* s);
  void add_weak_holder(WeakHolder* t);   void remove_weak_holder(WeakHolder* t);

  // VRAI DÈS QUE LE SEUIL DOUX EST FRANCHI. Lu par la boucle de répartition,
  // JAMAIS par une allocation.
  [[nodiscard]] bool pressure() const { return pressure_; }

  // ⚠️ NON MESURÉES, DÉCLARÉES TELLES. À mesurer avant d'être citées.
  static constexpr size_t kSoftBytes = 32u * 1024u * 1024u;
  static constexpr size_t kHardBytes = 64u * 1024u * 1024u;

  // ⚠️ FRÈRE EXACT DE InputStream::set_compact_at_for_tests() : sans elle,
  // aucune fixture n'atteint 64 Mio et la branche « tas plein » n'a AUCUN cas
  // discriminant. C'est la spec qui l'exige, pas un confort.
  void set_limits_for_tests(size_t doux, size_t dur);
  [[nodiscard]] size_t live_bytes_for_tests() const;
  [[nodiscard]] size_t collections_for_tests() const;

  // ⚠️ MODE DE TORTURE, ET IL N'EST PAS FACULTATIF : collecte à CHAQUE
  // frontière d'instruction. TOUTE la campagne web_js_* est rejouée avec, sous
  // ASan. C'est le seul moyen connu de trouver une racine oubliée avant qu'un
  // utilisateur ne la trouve, et le coût est un drapeau, pas une compilation
  // conditionnelle. S'il n'est pas livré par la tâche qui livre le GC, il ne
  // sera jamais livré.
  void set_gc_stress_for_tests(bool on);

 private:
  friend class Vm;      // ⚠️ `collect()` EST PRIVÉE, ET C'EST LE GARDE : un
  void collect();       // seul appelant, dans le safepoint. Personne ne peut
                        // déclencher une collecte pendant qu'un natif tient un
                        // Cell* nu. Vérifiable : grep -rn "\.collect()" src/web/
                        // -> UNE ligne.
  Cell* toutes_ = nullptr;
  bool  pressure_ = false;
};

[[nodiscard]] bool is_marked(const Cell* c);   // lu par DomBridge::drop_unmarked()
}  // namespace sshos::web::js
```

### 4.1 Les racines, exhaustivement — et la distinction que la conception 1 a ratée

**Phase 1, marquage :**

1. **`js::Vm::trace_roots()`** — la pile d'opérandes `[0, sp_)`, chaque `Frame` (fermeture,
   `this`, chunk, curseur d'argument), l'exception en vol, et l'**objet global du document**.
2. **`bind::DomBridge::trace_roots()`** — `node_proto_`, `doc_proto_`, et `atomes_`.
3. Rien d'autre. Aucune racine implicite, aucun `HandleScope`, aucun `Local<T>`.

⚠️ **DEUX ENRACINEMENTS, PAS UN, ET LES CONFONDRE COÛTE UN UAF.** L'argument « un seul point de
GC ⇒ pas de `HandleScope` ⇒ pas de racine à se rappeler d'enregistrer » est **à moitié faux**, et
la conception 1 en a produit une occurrence dans ses propres dix lignes (`node_proto_` apparaît
dans `wrapper_for()`, n'est ni membre déclaré ni tracé, et la liste des racines est présentée
comme close). Le point unique supprime l'enracinement **transitoire** — une valeur qui doit
survivre à une allocation dans le même natif. Il ne supprime **pas** l'enracinement
**persistant** : tout pointeur de cellule tenu par un membre C++ à travers plusieurs
instructions.

**Le garde qui manque, et il est vérifiable par `grep`** — à mettre au plan :
> **Tout membre C++ de type `js::Cell*` (ou dérivé) doit apparaître dans un `trace_roots()`.**
> Vérification : `grep -rn "js::\(Obj\|Str\|Fun\|Chunk\|Cell\)\* *[a-z_]*_;" src/web/bind/` et
> comparaison manuelle avec le corps de `trace_roots()`, au même titre que le garde
> `_GLOBAL__sub_I_`.

**Phase 2, tables faibles** (`WeakHolder::drop_unmarked()`) : la table d'enveloppeurs de
`DomBridge`, et la table d'internement du `Heap`.

**Phase 3, balayage** : parcours de `toutes_`, `delete` de tout ce qui n'est pas marqué,
`marked = false` sur le reste.

### 4.2 La table d'enveloppeurs est FAIBLE — le marché, dit en entier

**Ce que ça achète** : les cycles `JS → enveloppeur → fermeture → JS` sont ramassés. Ils vivent
**entièrement dans le tas marqué-balayé**, parce qu'au J3 il n'existe **aucune arête DOM → JS**
(décision 5, pas d'événements) — le premier cycle inter-tas arrivera au J7 avec les gestionnaires.
Et surtout : une table **forte** garderait une enveloppe immortelle par nœud touché, borné par
`Document::kMaxNodes` = 2²⁰. Le script `for (var i=0;i<200000;i++) document.createElement('div');`
en ferait une fuite dans un tas plafonné à 64 Mio.

**Ce que ça coûte** : un état posé sur un enveloppeur que plus rien ne tient ne survit pas à une
collecte. **C'est précisément pourquoi les expandos sont interdits au J3** (§3.2) : la table
faible redevient *saine par construction*, un enveloppeur n'a plus aucun état à perdre, il est
intégralement reconstructible depuis le `NodeId`, et la purge cesse d'être observable.

```cpp
js::Obj* DomBridge::wrapper_for(dom::NodeId n) {
  const uint64_t cle = pack(n).bits;
  const auto it = enveloppeurs_.find(cle);
  if (it != enveloppeurs_.end()) return it->second;   // IDENTITÉ : body === body
  js::Obj* w = tas_.new_foreign(this, pack(n),
                                n == doc_ ? doc_proto_ : node_proto_);
  if (w == nullptr) return nullptr;                   // plafond : l'appelant PROPAGE
  enveloppeurs_.emplace(cle, w);
  return w;
}

void DomBridge::drop_unmarked() {
  for (auto it = enveloppeurs_.begin(); it != enveloppeurs_.end();) {
    it = js::is_marked(it->second) ? std::next(it) : enveloppeurs_.erase(it);
  }
}
```

### 4.3 Le point de collecte unique, et ce qu'il achète

```cpp
// dans Vm::dispatch(), EN TÊTE DE BOUCLE -- LE SEUL SAFEPOINT DU JALON
for (;;) {
  in.poll();                                   // §6.1 : à CHAQUE instruction
  if (heap_.pressure()) heap_.collect();       // AVANT le test d'arrêt : un
  if (in.stopped()) {                          // script coupé laisse un tas propre
    suspended_ = true;
    return Step::Interrupted;
  }
  if (++steps_ > kMaxSteps) return Step::Aborted;
  const Op op = static_cast<Op>(code_[pc_++]);
  switch (op) { /* exhaustif, -Wswitch -Werror */ }
}
```

`Heap::new_*()` **ne collecte jamais** : il alloue, met à jour la comptabilité et pose
`pressure_`. Conséquences, toutes charge-portantes :

- **La fenêtre où « un natif est sur la pile C++ » et « une collecte peut démarrer » est de ZÉRO
  instruction.** C'est la propriété sœur de la mesure du J2 sur `in_pump_`, et elle se vérifie de
  la même façon : `collect()` est privée, un seul appelant, `grep -rn "\.collect()" src/web/`
  rend **une** ligne.
- **Aucun `HandleScope`, aucun `Rooted<T>`** pour l'enracinement transitoire. Un natif de
  `web/bind` peut tenir un `js::Obj*` dans un local C++ à travers plusieurs allocations. Cette
  simplification supprime **en bloc** la famille de bogues la plus fournie de tout moteur JS.
- **`compile()` peut rendre un `Chunk*` nu** à un local C++ avant que quoi que ce soit ne
  l'enracine, parce qu'aucun Vm ne tourne à ce moment-là. Légal **à cause de** la règle.
- **Le dépassement du seuil doux est borné par UNE instruction**, soit au pire `Str::kMaxLength`
  (16 Mio) au-dessus de `kSoftBytes` (32 Mio) — donc sous `kHardBytes` (64 Mio).
- Propriété observable, et son cas : `collections_for_tests()` ne change **jamais** entre
  l'entrée et la sortie d'un appel `Foreign`. Cas :
  `web_js_no_collection_happens_inside_a_foreign_call`.

### 4.4 Un nœud DOM meurt sous un enveloppeur vivant — la chaîne complète, vérifiée

**Qui, en production au J3, peut faire mourir un nœud ? UN SEUL chemin**, et c'est celui qui
donne à `Mutation::destroy()` son appelant : `element.textContent = "…"` détruit les **enfants
directs** un par un (host.cpp). ⚠️ **`removeChild` NE DÉTRUIT PAS** : `DomHost` l'écrit en
termes de `Mutation::remove()`, qui **détache** (mutation.cpp) — c'est la sémantique DOM
correcte, et c'est ce qui rend `var d = p.removeChild(c); …; p.appendChild(d);` légitime.
Vérifié : `grep -rn "\.destroy(" src/` ne rend qu'un site de production, `host.cpp`.

1. `Mutation::destroy(n)` détache, **laisse les enfants VIVANTS et détachés**, efface les
   entrées `id` (`forget_id`), `++s.gen` (en sautant zéro), rend le créneau à `free_`.
2. `Document::alive(n)` devient faux : `gen` discordante.
3. Tout `get_property`/`set_property`/`call_method` sort à sa **première ligne** :
   `if (!doc_->alive(self)) return HostStatus::StaleHandle;` (host.cpp, trois fois).
4. `map_status(StaleHandle)` → `ForeignStatus::Stale` → le pont **LÈVE** un `TypeError`
   (« nœud détruit »). **JAMAIS `undefined`** — rendre `undefined` ferait de la destruction d'un
   nœud un silence lisible.
5. `enumerate()` rend `Stale` lui aussi (§3.1) : c'est le §0.4, et c'est la seule fissure que le
   J2 laissait dans une histoire de péremption sinon étanche.
6. **L'enveloppeur SURVIT** tant que JS le référence : `typeof n === "object"` reste vrai,
   `n === n` reste vrai, seule toute lecture ou tout appel lève. Il part au premier balayage où
   plus rien ne le tient.
7. Le créneau est recyclé en `gen+1` : la clé de `enveloppeurs_` devient **différente**, donc une
   enveloppe périmée n'est **jamais** servie pour un nœud neuf. Cas :
   `web_bind_a_recycled_slot_never_reuses_a_wrapper`.

⚠️ **ET LE REBOUCLAGE DE `gen` EST ACQUIS DANS LE CODE, PAS HYPOTHÉTIQUE.** `mutation.cpp` écrit
`++s.gen; if (s.gen == 0) s.gen = 1;` sous le commentaire « LE REBOUCLAGE SAUTE ZÉRO » : seul le
cas zéro est gardé. `free_` étant **LIFO**, une boucle `p.textContent = "x"` recycle **le même
créneau** à chaque tour ; après 2³² tours, `gen` revient à 1 et **un vieil enveloppeur désigne le
NOUVEAU nœud** — le pire cas, pas une faute mémoire mais une confusion d'identité. Ordre de
grandeur : dizaines de minutes à quelques heures, et **il n'y a aucune tuerie automatique**.
**Correctif de trois lignes, au plan** : à `gen == UINT32_MAX`, ne pas repousser l'index dans
`free_` — le créneau est retiré, un sur quatre milliards, et l'affirmation « JAMAIS » devient
vraie pour toujours. Sinon, l'écrire comme une borne connue et non fermée ; **ne pas écrire
« JAMAIS » sans le correctif.**

### 4.5 ⚠️ Ce que ce ramasse-miettes NE fait PAS — une déclaration, pas un oubli

`host.cpp` promet, **en toutes lettres** : « *le nettoyage récursif d'un sous-arbre entièrement
orphelin est précisément le travail du ramasse-miettes de web/bind, J3* ». Et `mutation.hpp`
annonce que l'appelant de production de `destroy()` est ce ramasse-miettes.

**Le J3 ne le livre pas, et REFUSE la seconde promesse comme mal posée.** *Un nœud DOM est
vivant parce qu'il est dans l'arbre, pas parce que JavaScript le pointe* : un GC JS qui
détruirait les nœuds non référencés par JS **effacerait la page**. Les deux tas ne sont pas
reliés. Le ramasse-miettes du J3 collecte des **enveloppes**, jamais des nœuds — et `destroy()`
gagne quand même son appelant de production, par la chaîne `textContent`.

**Ce que ça coûte, chiffré et nommé** :
```js
for (var i = 0; i < 2e6; i++) document.createElement('div');   // ~10 % de kMaxSteps
```
Chaque nœud naît détaché, jamais inséré, jamais détruit. Les enveloppes se collectent
proprement (table faible), le tas JS reste plat, **et les créneaux `Document::Slot` ne reviennent
jamais**. `kMaxNodes` = 2²⁰ est franchi ; au-delà, `create_element` rend `kNullNode` →
`HostStatus::Throws` → exception → rangée visible, **définitivement, pour toute la vie de la
page, y compris pour l'analyseur**. Borné, nommé, jamais silencieux — mais c'est un **wedge**.

**Et un ramasse-miettes de DOM est HORS DE PORTÉE de la couture du J2, et c'est le résultat
honnête de l'expérience que ce jalon monte.** Décider qu'un nœud est mort exige de partir de
`doc.root()` + des enveloppes marquées et de balayer l'arène — donc un `Document&` ou un verbe
d'énumération neuf dans le pont. `HostObject` a **cinq** virtuelles et **aucune** n'est
`alive()` ni un itérateur. **Le protocole d'objet hôte du J2 est suffisant pour LIRE et MUTER,
insuffisant pour RÉCOLTER.** Il faut l'écrire, et **corriger le paragraphe de `host.cpp` à la
tâche qui touche ce fichier** — pas le laisser pourrir, c'est exactement le mode de
pourrissement que le recompte du J2 a trouvé sur `create_comment()`.

Le chantier réel (GC de sous-arbres orphelins + nettoyage de la table d'identifiants +
appartenance à l'arbre dans `element_by_id` + durée de vie des expandos) forme **un seul
chantier à quatre symptômes**, et c'est un chantier de **J4**. Le J3 livre à la place :
- la **borne nommée** ci-dessus ;
- un compteur `Document::live_for_tests()` visible, pour qu'un `createElement` en boucle ait un
  fil à tirer ;
- un cas symétrique côté DOM : *N nœuds créés et lâchés, un GC, le compte de nœuds vérifié
  INCHANGÉ* — sans lui, la fuite est invisible à toute la campagne.

---

## 5. Réentrance — `document.write` pendant l'analyse

### 5.1 Le chemin complet, dix maillons, vérifié dans le code

Source : `<body><p>a<script>document.write("<b>gras")</script>b</p></body>`, entièrement
alimentée et close.

```
[1] HtmlPage::layout(cols, in) -> parser_->pump(in)
      Le RAII `Marque` pose in_pump_ = true à l'entrée du corps (parser.cpp).
[2] TreeBuilder::accept(</script>) -> Action::RunScript
      pump() pose suspended_ = true, appelle in_.push_insertion_point() (le point
      naît à pos_, DEVANT la queue « b</p></body> » NON consommée) et REND LA MAIN.
      Le destructeur de `Marque` remet in_pump_ = false.
      ⚠️ C'EST CETTE LIGNE-LÀ QUI REND TOUT LE RESTE POSSIBLE.
[3] HtmlPage::layout(), branche de REPRISE en TÊTE de boucle (§5.2)
      js_->run_script(ps.text, ps.src, ps.element, in)
[4]   bind::PageBindings : to_utf16(utf8) -> compile() -> Chunk*
[5]   js::Vm::dispatch(in) : boucle de répartition, safepoint en tête
[6]     OpGetProp "write" sur l'enveloppe du document
          -> DomBridge::get -> Fun{ForeignMethod, payload, "write"}
[7]     OpCallMethod : coercition des arguments D'ABORD (§3.3), puis
          -> DomBridge::call(pack(doc_), u"write", argv, 1, out)
[8]            to_utf8(*argv[0].as_str())      <- LA FRONTIÈRE DE LA DÉCISION 4
               hote_.call_method(doc_, "write", {HostValue{std::string}}, out)
                 ^ VIRTUELLE, PAR LA BASE : c'est ici que la vtable de DomHost
                   cesse d'être jetée par --gc-sections
[9]              DomHost::call_method, branche "write" : vérifie NodeKind::Document,
                 l'arité, as_string, puis `if (!write_) return Throws;`
                 -> write_(s), le std::function posé par HtmlPage
[10]               HtmlParser::document_write : in_pump_ == FAUX -> PAS de refus
                     InputStream::write_at_insertion_point("<b>gras")
                       insertion_points_ non vide      -> pas NoInsertionPoint
                       written_ + 7 <= kMaxWrittenBytes -> pas Quota
                       insert_at(points.back(), s)
                         ⚠️ ET LE POINT AVANCE DE 7 (`if (ip >= at) ip += size`)
                         ⚠️ compact() en queue : NO-OP au seuil de production (§0.1)
                       -> WriteOutcome::Written
      déroulement : Written -> HostStatus::Ok -> HostUndefined -> Value::undefined()
[11] Fin du script -> ScriptOutcome::Completed
      note_script_outcome(ps.element, o)   <- lecteur de PendingScript::element
      parser_->resume_after_script()       : pop du point + revalidate (CORRIGÉE, §8.1)
      pump() reprend et tokenise « <b>gras » PUIS « b</p></body> ».
      Le théorème `at >= pos_` a tenu parce que RIEN n'a consommé entre le push et le pop.
```

### 5.2 Le corps exact de `HtmlPage::layout()`

```cpp
Halt HtmlPage::layout(uint16_t cols, Interrupt& in) {
  cols_ = cols;
  while (!parse_done_) {
    // ⚠️ CE TEST PRÉCÈDE pump(), ET C'EST LA MOITIÉ DU CHEMIN DE REPRISE.
    // Après un Halt::Stopped rendu AU MILIEU d'un script, suspended_ est encore
    // vrai : appeler pump() ici ne ferait qu'incrémenter reentry_refusals_
    // (vérifié, parser.cpp:8-11) -- un compteur conçu pour rendre VISIBLE un
    // resume_after_script() oublié deviendrait du BRUIT sur chaque reprise, et
    // le seul signal de gel silencieux du module serait perdu.
    // C'est aussi le SEUL APPELANT DE PRODUCTION de HtmlParser::suspended()
    // (quatorzième orpheline du §11), et il n'est PAS de la cérémonie.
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
        // (Les huit chemins de sortie du J2 sont ceux de HtmlParser, pas d'ici.)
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
      // laisserait la branche de reprise ci-dessus SANS PRODUCTEUR. On retombe
      // en tête de boucle, où suspended() est vrai.
      case html::ParseStatus::AwaitingScript: break;
    }
    maybe_restart_encoding();
  }
  return builder_.rebuild(doc_, cols, in, reports_, list_);   // <- §7.2
}

bind::ScriptOutcome HtmlPage::lancer_ou_reprendre(Interrupt& in) {
  if (!js_) {
    // ⚠️ CONSTRUIT À LA PREMIÈRE SUSPENSION : une page sans <script> n'alloue
    // aucun état JS. Cas : web_page_html_a_page_without_script_builds_no_bindings.
    // Et c'est ICI que `dom::DomHost host_{doc_}` naît -- LA LIGNE que le §11
    // cherche depuis le J2 et que son grep ne rendait pas.
    // ⚠️ LA LAMBDA PASSE PAR `parser_` (LE std::optional), JAMAIS PAR UNE
    // RÉFÉRENCE SUR L'OBJET : restart_with() fait parser_.emplace(...), et une
    // référence capturée pendrait après le premier redémarrage d'encodage --
    // un document.write dans un analyseur détruit, en Release, en silence.
    js_.emplace(*heap_, doc_,
                [this](std::string_view s) { return parser_->document_write(s); });
  }
  const html::PendingScript& ps = parser_->pending_script();
  return js_->script_in_flight() ? js_->continue_script(in)
                                 : js_->run_script(ps.text, ps.src, ps.element, in);
}
```

### 5.3 Les SEPT règles de réentrance

**R1 — `pump()` n'est JAMAIS réentrée, et le J3 n'élargit pas la fenêtre d'un octet.**
Vérifié dans `parser.cpp` : `in_pump_` (RAII) et `insertion_points_` non vide ne sont vrais
ensemble qu'entre `in_.push_insertion_point();` et `return ParseStatus::AwaitingScript;` — **une
seule instruction**, dont le déroulement détruit `Marque`. **Le J3 n'ajoute AUCUNE ligne dans
`pump()`**, et le seul site d'appel de `run_script`/`continue_script` vit dans
`HtmlPage::layout()`, hors de la boucle du tokeniseur.

⚠️ **La conception INVERSE — appeler le script depuis `case Action::RunScript`, ce qui est le
réflexe parce que le `PendingScript` y est sous la main — élargirait cette fenêtre à la durée
entière du script.** Alors **CHAQUE** `document.write` rendrait `NoInsertionPoint`, que
`DomHost` traite (à raison, host.cpp : « NoInsertionPoint N'EST PAS UNE ERREUR ») comme un
**non-échec** : le script se termine proprement, l'arbre est valide, rien n'est journalisé, et
**la moitié de la page a disparu**. C'est la version J3 du « rendu faux qui se lit sans se
remarquer », et **c'est le risque n° 1 du jalon**.

⚠️ **Et l'assertion qui discrimine n'est PAS `reentry_refusals_for_tests() == 0`** : ce compteur
compte des **pompes** pendant une suspension, pas des écritures refusées, et il resterait à zéro
même si le script tournait dans `pump()`. **L'assertion qui discrimine est que le `<b>` écrit
est DANS L'ARBRE**, par `HtmlPage::layout()`. Cas :
`web_page_html_a_script_that_writes_lands_in_the_tree`.
⚠️ L'en-tête de `tests/test_web_reentrance.cpp` porte une **déviation déclarée**
(« HtmlPage::layout() REPREND le script LUI-MÊME ») qui **doit être réécrite** : au J3 la porte
d'entrée devient la vraie.

**R2 — Le pont ne PEUT PAS piloter l'analyseur, et c'est STRUCTUREL.** Arête interdite neuve
`("web/bind", "web/html")` **plus** `EN_TETES[("web/bind","web/engine")] = {interrupt.hpp}`.
⚠️ **La paire seule ne suffit pas** : `bind` a besoin d'`Interrupt&`, donc l'arête
`("web/bind","web/engine")` existera, et sans entrée dans `EN_TETES` un
`#include "web/engine/html_page.hpp"` amènerait `web/html/parser.hpp` (vérifié :
html_page.hpp l'inclut) et **`HtmlParser` deviendrait un type complet dans `web/bind`**, en
contournant la seule arête ajoutée. Les deux lignes vont ensemble ou aucune.

**R3 — Un seul pilote.** `HtmlPage::layout()` est le seul appelant de `pump`, `append`, `close`,
`resume_after_script`, `run_script` et `continue_script`. Vérifiable :
`grep -rn "js_->run_script\|js_->continue_script" src/` → exactement deux lignes, toutes deux
dans `html_page.cpp`, **hors du `switch`**.

**R4 — Un script, un `resume_after_script()`, et pas un de plus.** Un `resume` de trop dépile le
point d'insertion du script **englobant** (le garde `if (!suspended_) return;` de
`resume_after_script()` existe pour ça) ; un `resume` de moins gèle le document. Il vit sur le
chemin de sortie unique de la branche, après `note_script_outcome()`, et **il n'est PAS appelé
sur `Interrupted`** — le seul cas où l'analyse ne reprend pas.

**R5 — Le VM n'est jamais réentré, et JE N'ÉCRIS PAS DE GARDE POUR ÇA.** Aucun verbe d'hôte ne
rappelle le VM au J3 : pas d'événements (décision 5), pas de rappels, aucun accesseur JS sur un
objet hôte, et la coercition passe par `Step::Pushed` au lieu de récurser (§3.3). Une garde de
réentrance sur `Vm::dispatch()` n'aurait **aucun producteur** — et le précédent du dépôt est
explicite (`InputStream::insert_at` : « une garde que rien ne discrimine se DÉCLARE, elle ne
s'écrit pas »). **Le jour où un gestionnaire d'événement existera (J7), c'est ICI qu'elle
s'écrira, avec son producteur, et ce paragraphe doit être retiré ce jour-là.**

En revanche **j'écris le refus de `run_script` pendant une suspension** :
`if (in_flight_) { ++runs_refuses_; return {Kind::Aborted, "…"}; }`, parce qu'il a un producteur
réel (un bogue de `HtmlPage`) et parce que le **frère exact** chez `HtmlParser::pump()` a fait
ses preuves : il transforme un gel silencieux en compteur observable.

**R6 — `document.write` imbriqué N'EXISTE PAS au J3, et il faut le dire.** Un `<script>` **écrit**
par `document.write` n'est pas exécuté pendant l'écriture : ses octets entrent dans le tampon, et
il ne s'exécutera qu'après `resume_after_script()`, quand `pump()` l'atteindra, avec un point
d'insertion **neuf**. **La profondeur d'`insertion_points_` ne dépasse donc JAMAIS 1 au J3.**
La pile reste la bonne structure (le WHATWG l'exige, elle coûte un `vector` vide), mais
**l'argument du J2 pour une PILE plutôt qu'une case reste SANS PRODUCTEUR après le J3** — c'est
une orpheline que ce jalon ne ferme pas, et le prétendre serait faux. ⚠️ **Ne pas écrire dans un
rapport de tâche que le J3 « exerce la pile » : il exerce une pile de hauteur 1.** Producteur
réel : J5a (une tranche réseau qui arrive pendant qu'un script écrit) ou J7.

**R7 — Un script qui a tourné GÈLE le redémarrage d'encodage.** `maybe_restart_encoding()` gagne
`if (restarted_ || scripts_executes_) return;`. Vérifié nécessaire : `clear_children()` passe par
`remove()`, qui **détache sans incrémenter `gen`** — donc les enveloppes du pont restent
**VALIDES** et pointent un arbre détaché ; `x.appendChild(y)` muterait silencieusement un
sous-arbre que personne ne peint, et le même script serait **ré-exécuté** sur un `js::Vm` dont
les globales sont intactes (donc un `if (!window.fait) { window.fait = 1; document.write(…) }`
— le motif le plus courant d'un script à écriture — **ne s'exécuterait jamais la seconde fois**,
et son contenu disparaîtrait). C'est le frère exact du `builder_ = paint::ReadingModeBuilder{}`
que le J2 a dû ajouter dans `restart_with()`, pour la même raison écrite sur place :
*un état de reprise qui survit à la disparition de son sujet*. Un redémarrage **avant** le
premier script reste licite (le `<script>` sera rencontré à nouveau sous le bon décodeur), et
`restart_with()` doit alors **détruire `js_`** (nouvel objet global : les globales d'un document
jeté ne survivent pas).

⚠️ **Le correctif de la conception 1 — `if (realm_->in_flight()) realm_->abandon();` en tête de
`maybe_restart_encoding()` — est INATTEIGNABLE** avec cette boucle : `Interrupted` fait
`return Halt::Stopped` **avant** la fin du corps de boucle, et la branche de reprise fait
`continue`. C'est, par la doctrine du dépôt, une garde que rien ne discrimine. `scripts_executes_`
est la bonne forme.

### 5.4 La bombe à retardement à désamorcer — le huitième chemin de sortie

`parser.cpp` documente en toutes lettres : après `</html>`, `tb_stopped_` est vrai, les jetons
n'atteignent plus le constructeur d'arbre, donc **un `<script>` placé là ne produit ni
`RunScript`, ni suspension, ni élément dans le DOM, ni même la rangée du mode lecture.** Mesuré
au J2 : `<p>a</p></html><script>alert(1)</script><p>b</p>` → 0 suspension, arbre réduit à
`<p>a</p>`. Le motif est extrêmement courant (analytique, widget de chat, pixel de suivi).
**Au J3, le symptôme est « ce site ne marche pas », sans le moindre fil à tirer.**

Trois issues étaient sur la table : (a) implémenter le mode « after body » — c'est du J5a, et ça
change la sortie de milliers de cas html5lib ; (b) ne plus arrêter le constructeur d'arbre sur
`</html>` — une ligne, mais un risque de régression sur les oracles ; (c) le **compter**.

**Retenu : (c) au J3, (a) au J5a.** Le J3 livre, dans la branche `else` de `if (!tb_stopped_)`
de `parser.cpp`, la reconnaissance d'une balise ouvrante `script` et un compteur
`HtmlParser::scripts_dropped_after_html_for_tests()`, plus un cas qui le mesure. **Aucune rangée
n'est émise** : le canal de diagnostic retenu est `ScriptReport`, indexé par `dom::NodeId` du
`<script>` — et ici **l'élément n'entre jamais dans l'arbre**, donc il n'y a rien à indexer.
L'émettre exigerait de fabriquer un nœud de synthèse dans le DOM (visible depuis
`getElementById`, `firstChild`, `textContent`), ce qui contredirait le canal choisi. **Un
compteur maintenant, une rangée quand le mode « after body » donnera un vrai nœud.** Ne rien
faire du tout serait accepter un silence sur un chemin dont on sait déjà qu'il est fréquent.

---

## 6. Interruption

### 6.1 ⚠️ D'abord une correction de la décision 2 telle qu'elle est FORMULÉE

La décision 2 dit « l'interruption a UN SEUL point de consultation dans la boucle de
répartition ». **C'est vrai de l'EXÉCUTION et faux du MODULE**, et le laisser passer
reproduirait **mot pour mot** la faute que `interrupt.hpp` a déjà corrigée sur lui-même :
*« Ce commentaire disait "après chaque ligne logique repliée" : c'était vrai de `layout()`
elle-même, et faux du fichier entier. »*

**Il y a QUATRE boucles longues dans `web/js` + `web/bind`. La liste est close, et chacune porte
son poll :**

| # | Boucle | Grain | Pourquoi elle ne peut pas être omise |
|---|---|---|---|
| 1 | `Vm::dispatch()` | **une instruction de bytecode** | le safepoint, §4.3 |
| 2 | `Lexer::next(Interrupt&)` / `Parser::parse(Interrupt&)` | un jeton / un nœud | **sans ça, un script minifié de 1 Mio est UN SEUL appel sans une consultation** : le moteur cesse de répondre pendant toute la compilation. C'est le défaut que `kFeedSlice` existe pour fermer côté HTML, réintroduit par la porte neuve. |
| 3 | Les natifs qui bouclent (`join`, `repeat`, `split`, concaténation) | par élément / par bloc | la signature le rend **structurel**, voir ci-dessous |
| 4 | `Heap::collect()` | **AUCUN, et c'est délibéré** | interrompre un marquage à mi-chemin laisse `marked` incohérent ; reprendre exigerait un GC incrémental avec barrières d'écriture, c'est-à-dire un autre moteur. **C'est la seule section vraiment ininterruptible de `web/js`**, bornée par le nombre de cellules vivantes. **À MESURER au J3** contre le budget de 100 ms du §14.3, protocole de `kMaxFileBytes`. Ne pas le citer avant de l'avoir mesuré. |

**Le grain retenu pour le safepoint est UNE INSTRUCTION**, et `Interrupt` porte déjà la
raréfaction (`kPollInterval` = 256, vérifié dans `interrupt.cpp` : `if (++ops_ < kPollInterval)
return;`). Un budget local de 256 opcodes **par-dessus** donnerait une consultation réelle tous
les 65 536 opcodes — trop. C'est le même choix que `Tokenizer::next()` (« Interrupt EST
CONSULTÉE UNE FOIS PAR OCTET CONSOMMÉ, EN UN SEUL ENDROIT »), pour la même raison, et il enlève
un paramètre qui n'aurait servi qu'à se tromper.

```cpp
// src/web/js/native.hpp
// ⚠️ `Interrupt&` EST DANS LA SIGNATURE DE TOUS LES NATIFS, y compris ceux qui
// n'en ont pas besoin : un natif qui boucle ne PEUT PAS être écrit sans l'avoir
// sous la main. La discipline devient une signature.
using Native = Completion (*)(Vm& vm, const Value& self, const Value* argv,
                              size_t argc, Interrupt& in);
struct NativeEntry { std::u16string_view nom; Native fn; uint8_t arite; };
// ⚠️ `inline constexpr`, JAMAIS une fabrique : un std::u16string_view sur un
// littéral u"" est constexpr-constructible, un pointeur de fonction aussi.
inline constexpr std::array<NativeEntry, kNativeCount> kNatives = { /* ... */ };
```

### 6.2 Les instructions qui peuvent être longues — liste close, chacune bornée

| Chemin | Coût réel | Borne posée par le J3 |
|---|---|---|
| `Op::Add` sur deux chaînes | O(len) — `s = s + s` en boucle atteint des Mio | `Str::kMaxLength` = 8 M unités → `RangeError`. **NON MESURÉE.** |
| `host_get("textContent")` → `collect_text()` | parcourt **tout le sous-arbre**, jusqu'à `kMaxNodes` = 2²⁰, **sans consulter aucune `Interrupt`** — vérifié dans host.cpp, et son propre commentaire dit qu'il devient vivant au J3 (« `document.body.textContent` est la première ligne que quiconque écrit ») | **`kMaxTextContentBytes` = 8 Mio** dans `collect_text()`, dépassement → `HostStatus::Throws`. ⚠️ **Une borne sur l'ENTRÉE, PAS un `Interrupt&` de plus** : ajouter le paramètre changerait les cinq virtuelles, donc la surface d'O5, donc `test_web_host.cpp` et `test_web_reentrance.cpp` — et la spec maîtresse dit que si la réécriture touche `HostObject`, c'est que la couture était mauvaise. |
| `set_property("textContent")` sur Element | détruit les enfants **directs** | `kMaxNodes` |
| `insert_before()` → `touch()` | **O(profondeur) par insertion** | §8.3 — c'est le quadratique du J2 qui revient par la porte neuve |
| `document.write` → `insert_at()` | O(queue non consommée) par écriture | §10.4 — c'est le quadratique du J3 |
| `compile()` | bornée à l'entrée par `kMaxScriptBytes` = 1 Mio | refus nommé au-delà. ⚠️ **La compilation n'est PAS reprenable** : elle poll et ABANDONNE. Sous rafale continue de `Stop`, elle recompile sans converger — c'est le **résidu déclaré du J2** (§12 : « un `Stop` par tour reste un pied de nez que rien ne borne »), pas un résidu neuf. |

### 6.3 Dans quel état le DOM est laissé quand un script est interrompu

**Réponse courte : dans un PRÉFIXE exact de ses mutations, toujours dans un arbre légal, jamais
rejoué.** En détail, quatre points, aucun n'est confortable et c'est normal :

**(a) L'arbre est TOUJOURS bien formé, jamais à moitié recousu.** Le safepoint mord **entre deux
instructions de bytecode**, donc entre deux appels d'hôte complets. `DomHost` construit **une
`Mutation` par appel** (`Mutation mut(*doc_);` en tête de `set_property` et de `call_method`,
vérifié) : un verbe est atomique vis-à-vis de l'arbre, il n'y a pas de transaction ouverte à
laisser en plan. Et `Document` n'a **aucune méthode publique non-const** : rien d'autre que
`Mutation` ne peut avoir laissé l'arbre à moitié cousu. **Ce n'est pas de la chance : c'est
parce qu'`Interrupt` n'entre pas dans `web/dom`.**

**(b) IL N'Y A PAS DE RETOUR EN ARRIÈRE, ET IL NE PEUT PAS Y EN AVOIR.** Les mutations déjà
appliquées restent. `Mutation` n'a aucun journal, et lui en donner un voudrait dire un verbe
d'annulation, donc une **seconde porte d'écriture**, donc la fin de la promesse « il n'existe pas
d'autre porte à oublier de brancher ». Un script coupé après 3 `appendChild` sur 10 en laisse 3.
Ce qui est laissé de travers, ce sont les invariants du **SCRIPT**, jamais ceux du DOM :
`p.removeChild(a); p.appendChild(b);` coupé entre les deux laisse un arbre parfaitement valide
qui ne veut rien dire. **C'est acceptable UNIQUEMENT parce que le script reprend.**

**(c) LA VM SURVIT, ET C'EST CE QUI ÉVITE LE PIRE.** `run_script` rend `Interrupted`, `HtmlPage`
**n'appelle PAS `resume_after_script()`** et rend `Halt::Stopped`. `suspended_` reste vrai, le
point d'insertion reste poussé, la pile de trames et le tas restent intacts. La passe suivante
voit `script_in_flight()` et appelle `continue_script(in)`, qui reprend **à l'instruction
exacte**. Ça se branche **sans toucher** à la boucle de `RendererCore`, qui fait déjà exactement
ce qu'il faut (vérifié, renderer.cpp) :
```cpp
interrupt_->reset();
const Halt h = st.page->layout(st.cols, *interrupt_);
st.needs_layout = (h != Halt::Done) && !arret_definitif();
```
⚠️ **Rejouer le script depuis le début serait le défaut le plus cher de tout le jalon** : les
3 `appendChild` déjà faits deviendraient 6, la page serait fausse, **et rien — pas un test, pas
un sanitizer, pas un utilisateur — ne le signalerait**. C'est la justification opérationnelle de
la décision 2 : sans pile explicite, la reprise exigerait de rendre la main depuis le milieu
d'une récursion C++, ce qui ne se fait pas. Cas :
`web_page_html_an_interrupted_script_resumes_it_does_not_replay_it` (compte de nœuds après deux
passes = celui d'une passe non interrompue).

**(d) LE TAMPON D'ENTRÉE AUSSI EST PARTIEL, et il ne faut SURTOUT pas reprendre l'analyse.** Un
script qui fait `write("<b>"); write("x"); write("</b>")` et qui est coupé après le deuxième
laisse `<b>x` dans le tampon. Si `layout()` appelait `resume_after_script()` là, le tokeniseur
consommerait un `<b>` non fermé, la règle EOF le refermerait, et l'arbre serait silencieusement
différent de celui que le script voulait. **C'est pour ça que la branche `Interrupted` rend
`Halt::Stopped` sans reprendre l'analyse** — le point d'insertion reste vivant, ce qui est
licite puisque rien ne consomme.

⚠️ **NOUVEAU AU J3, ET À ASSERTER PLUTÔT QU'À SUPPOSER : le point d'insertion survit au RETOUR
de `layout()`.** Au J2 aucun point d'insertion ne vivait entre deux appels. L'invariant `ip >=
pos_` reste vrai (rien ne consomme, rien n'appende : les branches `NeedInput` et « script en
cours » s'excluent), mais c'est **une propriété à asserter dans un cas**.

**(e) Si l'utilisateur a appuyé sur « Arrêter »**, `Interrupt::stopped()` reste vrai jusqu'à
`reset()` : la passe suivante rend `Stopped` immédiatement, le script n'est jamais repris, la
page reste telle quelle — bien formée, incomplète, **sans rangée d'erreur** (le script n'a pas
échoué, on l'a arrêté). C'est déjà la sémantique du J2 pour une analyse arrêtée, et c'est la
bande « Attendre / Arrêter » qui a informé l'utilisateur. **JAMAIS de tuerie automatique.**

**(f) Si l'interruption mène à une navigation**, `Page` est détruite, donc `PageBindings`, donc
`Vm`, donc `Document` : l'état partiel disparaît sans conséquence. `~PageBindings()` doit appeler
`remove_root_source` et `remove_weak_holder` sur le `Heap` **de la fenêtre**, qui lui survit.

### 6.4 `kMaxSteps` — un budget par script, et pourquoi il n'est pas négociable

Sans lui, `<script>while(1){}</script>` fait tourner la boucle de `RendererCore` **pour
toujours** : chaque tour rend `Halt::Stopped`, remet `needs_layout`, repart. Le moteur reste
répondant (il lit son socket à chaque tour) et **brûle 100 % d'un cœur indéfiniment**.
`RLIMIT_AS` ne borne pas le CPU, `oom_score_adj` ne s'applique pas, et « JAMAIS de tuerie
automatique » parle du **PROCESSUS**, pas d'un script.

```cpp
static constexpr size_t kMaxSteps = 200u * 1000u * 1000u;   // par SCRIPT, pas par page
```
Dépassement → `ScriptOutcome::Aborted` → rangée « ⟨script interrompu : budget d'exécution
épuisé⟩ », l'analyse **reprend**. ⚠️ **NON MESURÉE**, et elle doit l'être avant d'être citée :
protocole de `kFeedSlice` — dix passes, quatre formes de script, **minimum ET maximum
SÉPARÉS**, plus le pire intervalle entre deux consultations réelles d'`Interrupt` — avec la
règle de choix écrite **avant** de regarder les chiffres.

⚠️ **`kMaxSteps` est PAR SCRIPT et le nombre de scripts par page n'est pas borné** : ce n'est
donc pas un budget de page. Le résidu « rafale de `Stop` » du §12 reste ouvert et non aggravé.

### 6.5 ⚠️ La garde de récursion de l'analyseur

Un analyseur par descente récursive meurt sur `((((((…))))))`. **Le dépôt a déjà deux SIGSEGV
par récursion**, tous deux corrigés par une pile explicite, et `collect_text()` a été mesurée
tuant le processus à 100 000 niveaux à -O2 (60 000 survivant), les trames étant bien plus grosses
sous -O0+ASan.

`kMaxNestingDepth = 256` (même valeur et même esprit que `TreeBuilder::kMaxProfondeur`),
franchie → **erreur d'analyse NOMMÉE**, donc rangée visible. Une expression de 256 niveaux
n'existe pas dans du code humain ; 1 Mio de parenthèses existe sur une page hostile. Cas :
`web_js_a_thousand_nested_parens_is_a_named_refusal_not_a_crash`. **Le point de rupture réel doit
être mesuré avant que le chiffre ne soit cité.** Sans cette garde, le premier fuzz du J3 tue le
processus et on croira que c'est la VM.

---

## 7. Le diagnostic visible — sans polluer le DOM

Décision 6 : une exception non rattrapée devient une **rangée visible**, même mécanisme que
« ⟨script ignoré⟩ ». Ce mécanisme lit le **DOM** (`ReadingModeBuilder::rebuild(const
dom::Document&, …)`), donc l'information doit lui parvenir.

### 7.1 Trois voies, et deux sont des pièges

- **Attribut sur le `<script>`** (`data-termos-js`, retenu par les conceptions 2 et 3) —
  invalidation automatique par `touch()`, mais **le script le lit par `getAttribute`**, et
  surtout **la sérialisation canonique des fixtures html5lib compare les attributs** : chaque
  fixture à script divergerait. Et `Mutation::set_attr` rendrait **faux** sur un `<script>` que le
  script a lui-même détruit (un `<script>` enfant direct d'un élément vidé), donc le diagnostic
  disparaîtrait sans bruit. **Rejeté.**
- **Nœud Text enfant du `<script>`** — même problème de sérialisation, et il ment sur le contenu.
  **Rejeté.**
- **Retenu : un rapport HORS DOM, en-tête FEUILLE sous `web/paint`.** Même motif que
  `write_outcome.hpp` au J2, et **sous `web/paint` et non `web/bind` parce que
  `ReadingModeBuilder::rebuild()` doit le NOMMER dans sa signature, et que `web/paint →
  web/bind` est une arête interdite.**

### 7.2 `ScriptReport`

```cpp
// src/web/paint/script_report.hpp -- FEUILLE : n'inclut que web/dom/node.hpp.
namespace sshos::web::paint {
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
  static constexpr size_t kMaxMessageBytes = 512;   // il devient une RANGÉE :
                                                    // 8 Mio traverseraient le
                                                    // replieur mot à mot
};
}
```

`Block` gagne `uint64_t built_at_report = 0;` et la signature devient :
```cpp
[[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols, Interrupt& in,
                           const ScriptReport& reports, DisplayList& out);
```

La branche `(d)` de `build_block()` rend alors : **rien du tout** si le script a réussi ;
`⟨JavaScript : <message>⟩` en `attr::Dim`, `offset = kNoSource`, `node = b.owner`, si
`message_for(owner)` est non nul.

### 7.3 ⚠️ La rangée du J2 doit DISPARAÎTRE, et elle casse des golden — planifié, pas subi

`reading_mode.cpp` sème en dur « ⟨script ignoré : aucun moteur JavaScript avant le jalon 3⟩ »
pour **tout** élément `<script>`. Au J3, c'est **une affirmation fausse sur chaque page**. Elle
doit être supprimée, avec son cas
`web_paint_reading_mode_folds_the_ignored_script_row_instead_of_losing_it`, et **les golden de
`test_web_paint_golden.cpp` doivent être repris**. C'est la **tâche 0** du jalon — une rupture
planifiée, pas une surprise à la tâche 9.

---

## 8. Les défauts du J2 que le J3 rend ATTEIGNABLES — à corriger DANS le jalon

Ce ne sont pas des orphelines. Ce sont des **défauts**, éteints au J2 faute de script.

### 8.1 ⚠️ La revalidation, en DEUX moitiés — et la seconde n'est dans aucune conception

**Moitié 1 — la pile `open_`.** `revalidate_open_elements()` est
`while (!open_.empty() && !mut_.alive(open_.back().id)) open_.pop_back();` : elle balaie depuis
le **sommet** et s'arrête au premier vivant. Son propre commentaire reconnaît déjà l'écart
(« un nœud mort AU MILIEU de la pile […] y resterait »), et `destroy()` laisse les
petits-enfants **vivants et détachés**, donc le producteur existe au J3 :
```html
<div><span><script>
  var d = document.body.firstChild;   // <div>, ouvert, AU MILIEU de open_
  d.parentNode.textContent = "";      // détruit <div> ; <span> et <script> survivent
  document.write("<b>x</b>");
</script></span></div>
```
**Correctif retenu : le prédicat n'est pas la VIE, c'est la LIAISON.** `open_` est un chemin dans
l'arbre par construction ; une seule passe couvre les **trois** formes d'un coup (détruit,
détaché par `removeChild`, **déplacé** par `insert_before` — qui est un DÉPLACEMENT, vérifié
mutation.cpp) :
> couper `open_` au premier `i` tel que `parent_of(open_[i].id) != open_[i-1].id`, avec
> `parent_of(open_[0].id) == root_`.

⚠️ **Coût réel à budgéter, et c'est une vraie ligne de plan** : `TreeBuilder` ne tient qu'une
`Mutation`, pas un `Document`. Il faut donc **un second lecteur sur `Mutation`,
`parent_of(NodeId)`**, frère exact d'`alive()` (qui existe déjà pour cette raison précise).

⚠️ **Un correctif limité à « balayer TOUTE la pile et compacter » (conception 1) NE SUFFIT PAS** :
sur `removeChild` d'un élément ouvert, les trois entrées sont **vivantes**, la pile est
intacte, `insert_before` **réussit** sous un parent détaché, et le contenu écrit **plus tout le
reste du document** devient injoignable depuis `doc.body()`. Aucune assertion sur `open_.size()`
ou `alive()` ne discrimine ce défaut.

**Moitié 2 — les poignées EN CACHE hors de `open_` (§0.3), et c'est le trou le plus profond.**
`resume_after_script()` gagne, après la troncature :
```cpp
if (!mut_.alive(head_)) head_ = dom::kNullNode;
if (!mut_.alive(body_)) { body_ = dom::kNullNode; body_open_ = false; }
text_run_ = dom::kNullNode;
```
et les `if (X_.valid())` d'`ensure_head`/`ensure_body`/`append_char` deviennent `alive()`.
`html_` est sauf (la racine refuse `textContent` et `destroy()` refuse la racine, vérifié).

**Cas discriminant** — et il n'asserte ni `open_.size()` ni `alive()`, il asserte le **RÉSULTAT** :
après le script de §0.3, le `<title>` écrit **est atteignable depuis `doc.body()`/`doc.head()`**
et `Document::title()` le rend.

**Et faire remonter les refus.** Les `(void)mut_.insert_before(...)` de `tree_builder.cpp` sont
ce qui transforme une poignée morte en perte silencieuse. Au minimum un compteur
`TreeBuilder::insertions_refusees_for_tests()` : sans lui, **aucun oracle ne peut jamais
distinguer « rien à insérer » de « insertion refusée »**.

### 8.2 `element_by_id()` — les deux résidus réels (§0.6)

Correctif retenu, une seule tâche, un seul fichier : **vérifier l'APPARTENANCE À L'ARBRE** dans
`element_by_id()` — une remontée jusqu'à la racine, donc O(profondeur) sur un chemin appelé une
fois par fragment, pas par rangée. C'est **exactement** la forme que `document.cpp` réclame par
écrit (« la forme qui ferme les deux moitiés est de vérifier l'attachement ici »), et elle ferme
la moitié (b). Pour la moitié (a) — frère vivant, table effacée — la forme propre est que
`forget_id()` **cherche un successeur** parmi les éléments vivants portant l'`id`, ou que la
table devienne multi-valuée. ⚠️ **Écrire le correctif contre la cause du §12 ne marchera pas**
(le §12 se trompe de mécanisme).

### 8.3 ⚠️ Le quadratique de profondeur revient par la porte neuve — `Mutation::kMaxDepth`

C'est **littéralement** la leçon du J2 (« un correctif peut DÉPLACER un défaut : le quadratique
corrigé à la tâche 2 est réapparu à la tâche 7, mesuré PIRE qu'à l'origine »).
`TreeBuilder::kMaxProfondeur = 256` vit dans **web/html** ; JavaScript écrit par `Mutation`, qui
n'a **aucune** borne de profondeur, et `touch()` remonte la chaîne d'ancêtres à chaque insertion.

Chiffres **mesurés au J2** et inscrits dans `tree_builder.hpp` : 20 000 niveaux =
200 090 012 pas = 3 423 ms, soit n²/2. À 100 000 niveaux (`for (var i=0;i<1e5;i++){ var d =
document.createElement('div'); p.appendChild(d); p = d; }`), c'est ~5×10⁹ pas — la page met des
dizaines de secondes, la bande « Attendre / Arrêter » sort, et personne ne saura pourquoi.

**Correctif : `Mutation::insert_before()` refuse au-delà de `Document::kMaxDepth = 512`.**
512 > 256, donc **aucun comportement du J2 ne bouge** (le constructeur d'arbre aplatit à 256 bien
avant), et JavaScript reçoit `Throws` à 512.

⚠️ **CE QUE CETTE GARDE NE FERME PAS, et il faut l'écrire avant que quelqu'un ne la croie
complète** : la construction **PAR LE BAS** y échappe — `neuf.appendChild(chaine_detachee)`
mesure la profondeur du **PARENT**, pas la **hauteur** de l'enfant. Borner la hauteur exigerait
un champ par créneau tenu à jour en O(profondeur), c'est-à-dire le problème qu'on essaie de
fermer. **Résidu déclaré, J4, avec la mesure à faire.**

### 8.4 Les corrections de PROSE, à faire avant de s'appuyer dessus

1. `tree_builder.hpp` — `PendingScript::src` : « TOUJOURS VIDE au J2 » est **faux** (§0.5).
2. `docs/REPRISE-NAVIGATEUR.md` §12 — le mécanisme d'`element_by_id` est **faux** (§0.6).
3. `host.cpp` — la promesse « le nettoyage récursif […] est le travail du ramasse-miettes de
   web/bind, J3 » : **le J3 ne le livre pas**, et le refuse comme mal posée (§4.5). Réécrire à la
   tâche qui touche ce fichier.
4. `tree_builder.cpp` — le commentaire de `revalidate_open_elements()` qui affirme le contraire
   de ce que `destroy()` écrit (le §12 le signale déjà ; le corriger fait partie du correctif).
5. `input_stream.cpp` — la branche de rebasage de `compact()` : son paragraphe promet un
   producteur « J3/J5a ». **Le J3 ne le fournit pas** (§0.1) ; la date J3 doit tomber, comme celle
   d'`unconsume()` est tombée au recompte de la tâche 12. *Une exigence de retrait datée d'une
   tâche qui n'a pas livré l'appelant se périme en silence.*

---

## 9. Herméticité — et la preuve mécanique qui manquait aux trois

### 9.1 D'abord, la prémisse du brief est PÉRIMÉE — mesuré

« `couches.py` laisse passer un include relatif » **n'est plus vrai**. `refus()` porte
`if ".." in inc.split("/")` avec son témoin positif, et
`python3 tools/couches.py --essai` → **rc=0**, cinq positifs dont
`src/web/dom/faux.cpp (web/dom -> ..) via ../engine/page.hpp`. `--strict` → **rc=0**, une seule
`EXEMPTE` visible. **Ne pas reconcevoir contre un trou rebouché.**

### 9.2 ⚠️ LA PREUVE, ET AUCUNE DES TROIS CONCEPTIONS N'EN AVAIT UNE VALABLE

La conception 1 propose une liste de paires (ne prouve rien de transitif) ; la 2 propose un
`grep -rn '#include "' src/web/js/` (une discipline humaine, hors de `--strict`, et aveugle aux
orthographes `./`, `//`, `web/./`) ; la 3 propose le cordon `pur.hpp` (mesuré cassé, §0.2).

**Le compilateur la donne, en une ligne, immune à l'orthographe, à la transitivité, aux gabarits
et aux modules du J4** — mesuré fonctionnel sur un module existant :

```
g++ -std=c++20 -I src -MM src/web/js/*.cpp \
  | tr ' ' '\n' | grep 'src/web/' \
  | grep -v 'src/web/js/\|src/web/engine/interrupt.hpp'          # -> VIDE

g++ -std=c++20 -I src -MM src/web/bind/*.cpp \
  | tr ' ' '\n' | grep 'src/web/' \
  | grep -v 'src/web/js/\|src/web/bind/\|src/web/dom/\|src/web/engine/interrupt.hpp'   # -> VIDE
```

Complément au lieur, **insuffisant seul** (un `dom::NodeId` rangé dans un `Obj` est tout-inline
et ne produit aucun symbole indéfini) mais utile :
```
nm -uC build-release/CMakeFiles/sshos_core.dir/src/web/js/*.o | grep sshos::web::dom   # -> vide
```

### 9.3 `couches.py` — des RÈGLES, pas des paires, et ses trous à fermer

```python
_BIND_AUTORISE = {"web/js", "web/dom", "web/engine"}   # web/engine restreint par EN_TETES

def _js_interdit(a, b):
    """web/js n'inclut RIEN de web/ sauf les feuilles de web/engine, et n'est
    inclus QUE par web/bind. RÈGLE, pas énumération : web/css (J4) et web/http
    (J5a) sont interdits PAR DÉFAUT, jamais autorisés par oubli -- exactement la
    leçon que _browser_interdit() a coûté deux écritures."""
    if a == "web/js" and b.startswith("web/") and b != "web/engine":
        return True
    return b == "web/js" and a != "web/bind"

def _bind_interdit(a, b):
    if a == "web/bind" and b.startswith("web/") and b not in _BIND_AUTORISE:
        return True
    return b == "web/bind" and a != "web/engine"

# ⚠️ ET IL FAUT LES CÂBLER DANS refus(), à côté de _browser_interdit() -- la
# conception 3 les définit SANS LES APPELER, donc prédicats morts.
EN_TETES[("web/js",   "web/engine")] = {"web/engine/interrupt.hpp"}
EN_TETES[("web/bind", "web/engine")] = {"web/engine/interrupt.hpp"}
INTERDIT |= {("web/js", "daemon"), ("web/bind", "daemon")}
# ⚠️ LA BOUCLE `for _module in (...)` QUI FERME daemon EST UNE ÉNUMÉRATION DE
# MODULES EXISTANTS : web/js et web/bind n'y sont pas, et pourraient inclure
# daemon/journal.hpp sans un mot -- alors que c'est cette interdiction qui
# empêche mécaniquement HtmlPage de journaliser (§7.6). À réécrire en RÈGLE
# (« tout web/* sauf web/renderer »).
# ⚠️ ET LA MOITIÉ INVERSE, qui n'existe pour AUCUN module :
INTERDIT |= {("web/dom", "web/js"), ("web/dom", "web/bind"),
             ("web/html", "web/js"), ("web/html", "web/bind"),
             ("web/paint", "web/js"), ("web/paint", "web/bind"),
             ("web/text", "web/js"), ("web/text", "web/bind")}
# ⚠️ ET common/ EST LA SEULE COUCHE SANS AUCUNE RÈGLE DANS LES DEUX SENS. C'est
# le chemin à deux sauts entièrement autorisé -- web/js -> common/X.hpp ->
# web/dom/node.hpp -- et la promotion vers common/ est un geste DÉJÀ SANCTIONNÉ
# ici (l'exemption ("web/renderer","daemon") porte « Journal, à promouvoir dans
# common/ »). Une ligne le ferme :
INTERDIT |= {("common", "web/" + m) for m in ("js", "bind", "dom", "html", "paint",
                                              "text", "url", "engine", "loader",
                                              "wire", "renderer")}
```

**Trois trous mesurés à fermer en plus :**

1. ⚠️ **`web/js/../dom/host.hpp` échappe au garde `..`.** `scan()` ne retient une arête que si
   `c_de != c_vers` ; `couche("web/js/../dom/host.hpp")` rend `"web/js"` == `c_de`, donc l'arête
   est **jetée avant** que le test `".."` de `refus()` puisse la voir. Correctif : normaliser
   (`os.path.normpath`) dans `couche()`, ou lever le filtre de couche identique pour tout include
   contenant `..`, et ajouter le témoin.
2. ⚠️ **`scan()` ne balaie que `racine/src` — `tests/` est TOTALEMENT hors de portée**, alors que
   la justification entière de l'herméticité est un énoncé sur les tests (« `eval("1+2")` se
   teste sans arbre, sans réseau, sans processus »). Un `tests/test_web_js.cpp` qui inclurait
   `web/dom/document.hpp` pour « juste vérifier » ne ferait **rien** sonner. Balayer `tests/`
   avec une règle propre : `test_web_js*.cpp` interdit d'inclure `web/dom`, `web/html`,
   `web/paint` ; `test_web_bind*.cpp` autorisé.
3. **La phrase « `dom_bridge.hpp` est le SEUL fichier du dépôt qui inclue à la fois `web/js` et
   `web/dom` » n'est vérifiée par rien** — `couches.py` raisonne par couche, jamais par fichier.
   C'est un `grep -l` de trois lignes, ou c'est une phrase.

**Et chaque règle neuve gagne son témoin POSITIF ET NÉGATIF dans `essai()`**, parce que
`EN_TETES` a un mode d'échec que les paires n'ont pas — **refuser trop** :
- positifs : `web/js → web/html via web/html/parser.hpp` ; `web/js → web/engine via
  web/engine/page.hpp` (hors table) ; `web/bind → web/html via web/html/parser.hpp` ;
  `web/bind → web/engine via web/engine/html_page.hpp` (hors table) ; `web/paint → web/js` ;
  **`web/css → web/js`** — un module qui **n'existe pas**, et c'est LUI qui éprouve la moitié
  « par défaut », exactement le témoin qui manquait la dernière fois ; `web/js → daemon` ;
  `web/js/../dom/host.hpp`.
- négatifs : `web/js → web/engine via interrupt.hpp` ; `web/bind → web/js` ; `web/bind →
  web/dom via web/dom/host.hpp` ; `web/engine → web/bind` ; `web/js → common via
  common/overloaded.hpp`.

⚠️ Sans les négatifs, la règle neuve **casse la tâche 1 du jalon** en refusant trop.

### 9.4 Ce que ça rend possible, et c'est le critère

`tests/test_web_js.cpp` n'inclut que `harness.hpp`, `web/js/js.hpp`, `web/engine/interrupt.hpp`.
Le cas d'ouverture est littéralement :

```cpp
TEST(web_js_eval_adds_two_numbers_without_a_document) {
  js::Heap tas;
  js::Vm   vm(tas);
  Interrupt in;
  const js::Completion c = vm.eval(u"1+2", in);
  CHECK(c.kind == js::Completion::Kind::Normal);
  CHECK(js::is_number(c.value));
  CHECK_EQ(js::as_number(c.value), 3.0);
}
```

Aucun arbre, aucun réseau, aucun processus, aucun fichier.

⚠️ **Tests À PLAT dans `tests/`** — vérifié : `file(GLOB TEST_SOURCES … tests/test_*.cpp)`
**n'est pas récursif** (contrairement au `GLOB_RECURSE` de `src/`), donc un `tests/js/test_x.cpp`
serait ignoré **EN SILENCE**. Jamais de `.c`. `CMakeLists.txt` intouchable — ces fichiers y
entrent par le glob existant :
`test_web_js.cpp`, `test_web_js_lexer.cpp`, `test_web_js_vm.cpp`, `test_web_js_gc.cpp`,
`test_web_js_fuzz.cpp`, `test_web_js_bench.cpp`, `test_web_bind.cpp` (**O6** et **O7**), plus
l'extension de `test_web_reentrance.cpp` et de `test_web_page_html.cpp`.

⚠️ **Nommer pour ne pas aveugler `balayage.py`** : il indexe par nom **NU**, sans portée — c'est
ainsi que `Page::text_in_range` a disparu de sa liste (un homonyme avec appelant existait, §12).
**Jamais** `js::Parser`, `js::Vm::run()`, `js::Realm::layout()`. Les noms retenus
(`js::AstParser`, `js::Vm::dispatch()`, `js::Compiler::compile()`, `bind::PageBindings::run_script()`)
sont uniques dans tout `src/`. **C'est une contrainte de nommage imposée par l'outillage, et elle
doit figurer au plan de jalon.**

---

## 10. Ce qui est livré SANS APPELANT, et ce qui reste orphelin

### 10.1 ⚠️ Méthode de recensement — ne recopiez aucun chiffre du brief

```
grep -rn "ORPHELINE DÉCLARÉE" src/  | wc -l   ->  21   (tous sous src/web/)
grep -rn "ORPHELINE DÉCLARÉE" tests/ | wc -l  ->   2
```
Un **paragraphe** n'est pas une **entrée** du §15.1 (treize entrées, dont plusieurs couvrent
plusieurs symboles), et plusieurs symboles ne portent aucun paragraphe (les cinq virtuelles, les
énumérateurs de `HostStatus`). Ce qui suit compte des **SYMBOLES**.

### 10.2 FERMÉES par cette conception — avec un appelant de PRODUCTION réel

| Symbole | Appelant de production livré par le J3 | Chemin |
|---|---|---|
| **`dom::DomHost` — la classe ENTIÈRE** (§15.1 n° 4, « la plus grosse du jalon ») | `bind::PageBindings::host_{doc}`, membre | toute page `text/html` avec un `<script>` |
| **Les cinq virtuelles de `HostObject`** | `bind::DomBridge` via `dom::HostObject&`, **répartition DYNAMIQUE** | tout accès de script |
| `DomHost::set_write_hook()` (n° 3) | `HtmlPage::lancer_ou_reprendre()`, première suspension | `document.write` |
| `collect_text()` | `get_property("textContent")` | `document.body.textContent` |
| `HtmlParser::document_write()` (n° 2) | le crochet posé par `HtmlPage` | idem |
| `InputStream::write_at_insertion_point()` (n° 1) | `HtmlParser::document_write()` | idem |
| `Mutation::set_data()` (n° 5) | `set_property("textContent")` sur Text/Comment | `t.textContent = "x"` |
| `Mutation::destroy()` (n° 6) | `set_property("textContent")` sur Element | `p.textContent = "x"` |
| **`insert_before(before != kNullNode)`** (n° 7 — une **VALEUR**) | `call_method("insertBefore")` **[verbe neuf]** | `p.insertBefore(a, b)` |
| `TreeBuilder::pending_script()` / `HtmlParser::pending_script()` (14ᵉ) | `HtmlPage::lancer_ou_reprendre()` | tout `<script>` |
| **`HtmlParser::suspended()`** (14ᵉ) | la **condition** de la branche de reprise de `layout()` | tout script. **Pas de la cérémonie** : sans elle, une reprise après `Halt::Stopped` pomperait et polluerait `reentry_refusals_` |
| **`PendingScript::element`** (n° 12) | `HtmlPage::note_script_outcome()` → `ScriptReport` | tout script en échec |
| **`PendingScript::src`** (n° 10) | `run_script(..., ps.src, ...)` → **refus NOMMÉ** `Kind::Refused` | **fermée en AVANCE sur le J5a** : sans lecteur, un `<script src>` serait indistinguable d'un `<script>` vide — un silence là où la doctrine du module exige un refus nommé |
| **Branche discriminante de `revalidate_open_elements()`** (n° 8) | le script du §8.1 | et elle est **corrigée** dans le même geste |
| `HostStatus::NoSuchProperty` | `ForeignStatus::NoSuchProperty` → remontée de prototypes et `in` | `"foo" in node` |
| `HostStatus::NotWritable` | affectation ignorée (ES5.1 non strict) | `n.nodeName = "X"` |
| `HostStatus::StaleHandle` | `Stale` → `TypeError` | poignée périmée après `textContent =` |
| `HostStatus::WrongType` / `HostStatus::Throws` | `TypeError` / `Error` | mauvaise arité, quota, `kMaxNodes` |
| `WriteOutcome::Quota` | `document.write` en boucle | **rend `kMaxWrittenBytes` MESURABLE pour la première fois** |
| `Document::head()` / `element_by_id()` | 2ᵉ appelant : `document.head`, `getElementById` **[verbes neufs]** | — |

**Douze des quinze entrées qui « attendaient le J3 », plus les cinq énumérateurs de `HostStatus`
et deux « quatorzièmes ».** La n° 4 tombe **en bloc** (classe + 5 virtuelles + `collect_text()`).

### 10.3 ⚠️ NON fermées — et je refuse de leur fabriquer un appelant

| Symbole | Pourquoi le J3 ne la ferme pas | Producteur réel |
|---|---|---|
| **La branche de rebasage d'`InputStream::compact()`** | **§0.1 — MESURÉ** : `next()` compacte après chaque octet, donc `pos_ <= compact_at_` au repos ; le `compact()` d'`insert_at()` est un **no-op garanti** au seuil de production. **Les trois conceptions la déclaraient fermée ; les trois ont tort.** | J5a — une tranche réseau qui `append` pendant qu'un script écrit, c'est-à-dire le premier moment où une consommation et une insertion coexistent |
| **`WriteOutcome::NoInsertionPoint`** | Ses deux seuls chemins sont `in_pump_` (impossible, R1) et `insertion_points_` vide (impossible : le `push` précède l'exécution). Le `document.open()` implicite reste **non écrit et non écrivable**. Fabriquer un appelant serait l'erreur symétrique de celle que le J2 a refusée. | J7 (minuteries, événements) |
| **`HtmlParser::has_insertion_point()`** | conséquence directe : son lecteur annoncé est le discriminant « en analyse » / « `document.open()` implicite », qui n'existe pas | J7 |
| **Profondeur ≥ 2 d'`insertion_points_`** | R6 : les scripts ne s'imbriquent pas au J3, la pile reste à hauteur 1 | J5a ou J7 |
| **`Document::attr_names_for_tests()`** | Son commentaire annonce « son lecteur de production est `element.attributes`, web/bind, J3 ». **Je n'implémente pas `element.attributes`** : `getAttribute`/`setAttribute` couvrent le critère, et l'ajouter pour éteindre un marqueur serait de la surface non exercée. **Le paragraphe doit être CORRIGÉ, pas retiré** — son lecteur passe au J4 (`for (k in el.style)` sert la cascade). Précédent exact : `unconsume()` au recompte de la tâche 12. | J4 |
| `InputStream::unconsume()` | le tokeniseur « reconsomme » sans reculer (`peek()` + `temp_`) ; le VM n'a aucun flux d'octets. ⚠️ Définie **en ligne** : `atteignabilite.py` ne la verra jamais, son seul filet est son paragraphe | aucun connu, sans date |
| `Document::Document()` (défaut) | hors périmètre | J4, `about:blank` |
| `Document::doctype()` / `force_quirks()` (n° 11) | hors périmètre | J4, mode quirks |
| `Page::text_in_range()` / `source_at()` (n° 13) | hors périmètre. ⚠️ **Disparues de `balayage.py` par homonymie** avec `DisplayList::text_in_range()` : une disparition n'est pas une preuve d'appelant | J4, la sélection |
| Sens « frontière de RÉSEAU » de `ParseStatus::NeedInput` (n° 9) | hors périmètre | J5a, `web/http` |

### 10.4 Ce que le J3 livre LUI-MÊME sans appelant — et le garde qui le rend nul

**Zéro symbole neuf sans appelant de production ou suffixe `_for_tests`.** Ce n'est pas une
promesse, c'est un mécanisme, et il est **neuf** :

**O6 — LA COUVERTURE D'OPCODES ET DE NATIFS, EN ARBRE, SANS OUTIL.** `-Wswitch -Werror` garantit
qu'un opcode a une **BRANCHE** ; il ne garantit ni qu'il soit **ÉMIS**, ni qu'il soit **EXÉCUTÉ**.
Un opcode compilé mais inatteignable, ou un natif enregistré que rien n'appelle, est la version
« moteur JS » du défaut signature du dépôt — et il passerait sous `atteignabilite.py` (le lieur
voit la table, donc tout est atteint), **exactement comme les virtuelles**.

```cpp
// src/web/js/js.hpp
struct Stats { size_t gcs = 0, live_bytes = 0, peak_bytes = 0, ops = 0, frames_peak = 0; };
// ⚠️ SUFFIXÉS `_for_tests` PAR LA CONVENTION : écrits en production, lus par O6
// seul. Le second passage de balayage.py signalera le jour où plus aucun test
// ne les lit -- ce qu'un nom nu ne ferait pas.
[[nodiscard]] const std::array<uint32_t, kOpCount>&     op_counts_for_tests() const;
[[nodiscard]] const std::array<uint32_t, kNativeCount>& native_counts_for_tests() const;
```
Un cas unique, `web_js_oracle_o6_every_opcode_and_every_native_is_reached_by_the_corpus`, exécute
tout le corpus JS du jalon sur **un** `Vm` partagé et vérifie qu'aucune case ne vaut 0, **en
NOMMANT celles qui valent 0**. Un opcode ajouté sans être émis fait rougir la suite **le jour
même**. C'est le premier garde du dépôt qui ferme le défaut signature **par construction plutôt
que par relecture**, et il coûte une incrémentation par instruction — **à mesurer au banc**, à
côté du `in.poll()` déjà présent.

**Les autres gardes, déjà éprouvés :** le `std::visit` de `convert.cpp` avec
`sshos::overloaded` (une alternative de plus dans `HostValue` ou `js::Value` ne compile plus) ;
le `switch` exhaustif de `map_status()` sur les **six** `HostStatus` ; le `switch` exhaustif sur
`Op` ; `static_assert(kOpInfo.size() == Op::kCount)`.

**Suffixés `_for_tests`, donc hors du compte** : `Vm::runs_refused_for_tests()`,
`Vm::safepoints_for_tests()`, `Heap::set_limits_for_tests()`, `Heap::set_gc_stress_for_tests()`,
`Heap::live_bytes_for_tests()`, `Heap::collections_for_tests()`,
`PageBindings::log_dropped_for_tests()`, `DomBridge::wrappers_for_tests()`,
`TreeBuilder::insertions_refusees_for_tests()`,
`HtmlParser::scripts_dropped_after_html_for_tests()`, `Document::live_for_tests()`.

### 10.5 Orphelines NEUVES créées par ce jalon — déclarées d'avance

- **Aucune garde de réentrance sur `Vm::dispatch()`** — je ne l'écris pas (§5.3, R5). Le
  précédent du dépôt est explicite. Elle s'écrira au J7 **avec** son producteur.
- `js::Foreign::last_error()` n'a qu'un appelant (le VM), et c'est suffisant.
- `js::RootSource`/`js::WeakHolder` ont **deux** implémentations chacune au J3 (`Vm`+`DomBridge`,
  `DomBridge`+la table d'internement) : ni l'une ni l'autre n'est orpheline.

---

## 11. Risques — par ordre décroissant de dégât

**1. Le script exécuté depuis `pump()` — la page perd son contenu écrit, EN SILENCE.**
C'est le réflexe (la branche `case Action::RunScript` a le `PendingScript` sous la main). Elle
élargirait la fenêtre `in_pump_` d'une instruction à la durée entière du script, et alors
**chaque** `document.write` rend `NoInsertionPoint`, que `DomHost` traite (à raison) comme un
non-échec. Le script se termine, l'arbre est valide, rien n'est journalisé, **et la moitié de la
page a disparu.** Le seul cas qui discrimine vérifie que le `<b>` écrit est **dans l'arbre**, par
`HtmlPage::layout()`. `reentry_refusals_` ne le voit pas.

**2. Le rejeu d'un script interrompu.** Si `HtmlPage` appelait `resume_after_script()` sur
`Interrupted`, ou si `continue_script()` n'existait pas, chaque interruption rejouerait le script
et **doublerait ses effets de bord**. Symptôme : une page avec deux fois trop de nœuds,
grammaticalement correcte, sans erreur, sans plantage. ⚠️ **Et il arrive AUSSI par une porte que
la conception 2 n'a pas regardée** : `maybe_restart_encoding()` en fin de corps de boucle
(§5.3 R7). Les deux se ferment ensemble.

**3. La perte silencieuse par poignée en cache morte (§0.3, §8.1).** Aucune des trois conceptions
ne la portait. `head_.valid()` sur un mort → rempilé sur `open_` → `insert_before` refuse → le
`(void)` avale → le contenu écrit disparaît, l'arbre reste valide, `title()` ne rend rien.

**4. La table d'enveloppeurs indexée par `index` au lieu du `NodeId` empaqueté.** Un créneau
d'arène recyclé rendrait l'**ancien** enveloppeur au **nouveau** nœud : `node.nodeName` rend un
nom plausible et faux, sur un nœud qui existe. Ni le compilateur, ni ASan, ni aucun oracle
structurel ne le voient. `free_` étant LIFO, le recyclage est **immédiat**. C'est la ligne la
plus dangereuse de `web/bind`.

**5. La pile d'opérandes en `std::vector<Value>`.** Les natifs reçoivent `const Value* argv`
**pointant dans la pile**. Un `push_back` réallouant ferait pendre chaque `argv` que la trame C++
en cours tient. **Parade : `std::unique_ptr<Value[]>` de taille fixe `kMaxStack` alloué au
constructeur, plus un index — pas un vector.** Il n'y a alors aucun `push_back` où se tromper.
Coût : 1 Mio par document, sous `RLIMIT_AS` = 2 Gio.

**6. Une racine PERSISTANTE oubliée (§4.1).** `node_proto_`, `doc_proto_`, `atomes_`. Symptôme :
un `Obj*` libéré pendant qu'un membre C++ le tient → UAF en Release, visible sous ASan une fois
sur dix. Le dessin le rend improbable pour l'enracinement **transitoire** ; la seule preuve pour
le **persistant** est le **mode `gc_stress`** plus le garde par `grep` du §4.1.

**7. Le tas PARTAGÉ entre onglets.** Si `Vm::dispatch()` appelait `heap_.collect()` avec **ses
seules** racines au lieu de laisser le `Heap` parcourir son registre de `RootSource`, les objets
de l'onglet B seraient balayés pendant que l'onglet A tourne. Symptôme : un SIGSEGV dans un
onglet **qui n'a pas de script en cours**, non reproductible. Du même genre que le `std::deque`
de `Document` (« le risque le PLUS PROBABLE de ce jalon, parce que `std::vector` est le
réflexe »). Cas dédié : **deux documents, allouer dans l'un, collecter depuis l'autre, vérifier
que le premier n'a rien perdu.**

**8. ⚠️ Le quadratique de `document.write` — c'est le quadratique DU J3, il est structurel, et
il n'a AUCUN garde aujourd'hui.** `InputStream::insert_at()` coûte O(queue non consommée) par
écriture (`buf_.insert`). `for (i=0;i<10000;i++) document.write("x")` sur une queue de 8 Mio =
80 Gio de `memmove`. **`kMaxWrittenBytes` borne la SOMME des tailles écrites, jamais le produit
écritures × queue — il ne borne rien ici.**
⚠️ **Ce qui sauve le J3 est un ACCIDENT** : `HtmlPage::kFeedSlice` garde la queue minuscule (la
source arrive par tranches). **Au J5a, avec des tronçons réseau, l'accident disparaît.** À dire
dans le protocole de mesure, sinon la mesure passera à côté de ce qu'elle croit mesurer.
**À mesurer en premier**, protocole de `kMaxFileBytes` : 10 000 écritures d'un octet sur une
queue de 1 Mio, 4 Mio, 8 Mio. Mitigation si la mesure est mauvaise : un **tampon d'insertion
différé** dans `InputStream`, vidé paresseusement au prochain `next()`/`peek()`, ce qui coalesce
N écritures consécutives en un seul `memmove` — légitime précisément parce que rien ne consomme
entre le `push` et le `pop`.

**9. `kMaxWrittenBytes` devient MESURABLE, donc il DOIT être mesuré.** Le J2 écrit noir sur blanc
« NON MESURÉ, NON MESURABLE AU J2 — ne pas le citer comme un fait ». ⚠️ **Et `written_` n'est
JAMAIS remis à zéro** : le quota est cumulatif sur la vie de l'`InputStream`. Corollaire à
écrire : `restart_with()` fait `parser_.emplace(...)`, donc **remet le quota de 8 Mio à zéro** —
à dire avant de citer `kMaxWrittenBytes` comme « enfin mesuré ».

**10. `kMaxSteps` mal calibré.** Trop bas : des pages légitimes se font couper au milieu, et le
symptôme (« la page se charge à moitié ») est indistinguable d'un bogue d'analyse. Trop haut :
`while(1)` brûle un cœur pendant des minutes. **Et le premier relevé mentira** — c'est le motif du
dépôt (le premier relevé de `kMaxFileBytes` avait gravé 230,0 ms comme un fait alors que c'était
du bruit ; `kFeedSlice` a mesuré 40 % d'écart sur le même couple à dix minutes d'intervalle).

---

## 12. Ce qu'il faudra RÉÉCRIRE au J4 — nommé d'avance

| Ce qui tombera | Pourquoi c'est un choix J3 et pas une dette cachée |
|---|---|
| **`HostObject::property_names()` / `method_names()` rendent un `std::vector<std::string>` PAR VALEUR** | C'est la partie la plus faible de la couture du J2, et **c'est le J3 qui va la mettre en évidence** : `for (k in node)` appelle les deux et alloue une dizaine de `std::string` par tour ; O7 les appelle des milliers de fois par exécution. Au J4, `element.style` porte ~300 propriétés CSS. La spec maîtresse dit que si la réécriture du constructeur d'arbre touche `HostObject`, c'est que la couture était mauvaise — **le verdict tombera au J4, pas au J3**. La bonne réponse n'est pas de réécrire maintenant mais de **MESURER au J3** (coût de `for..in` sur un nœud, en allocations et en ns) pour que le J4 tranche sur un chiffre. Forme cible probable : `bool has_property(NodeId, std::string_view)` + énumération par index, sans allocation. |
| **`Foreign`** | Six virtuelles avec l'angle mort d'`atteignabilite.py`. Au J4 il faudra une seconde classe hôte (`CSSStyleDeclaration`) et un **accès indexé** (`el.childNodes[3]`), que la signature actuelle — indexée par `Str*` — oblige à passer par une conversion nombre→chaîne. **Prévoir `get_index`/`set_index`/`length` plutôt que d'improviser.** |
| **Le stockage des propriétés d'`Obj`** | Vecteur ordonné jusqu'à ~8 propriétés, table au-delà. Si le seuil n'est pas posé au J3, `for (i=0;i<1e5;i++) o['k'+i]=1;` est quadratique. L'anticiper coûte vingt lignes ; le découvrir coûte une tâche. |
| **Aucune analyse de portée à la compilation** | `GetGlobal`/`SetGlobal` par nom interné sur l'objet global, pas d'index de slot. Correct, lent, remplaçable **sans changer une signature publique**. |
| **Pas de générationnel, pas d'incrémental** | Impossible autrement : **`NPROC=0` interdit TOUT FIL**. Un GC incrémental **mono-fil** (marquage par tranches au safepoint) reste possible au J4 si la pause monde-arrêté se voit dans le budget de 100 ms. **À mesurer, pas à supposer** (§6.1, boucle n° 4). |
| **La table d'internement des noms** | Faible et purgée dès le J3, mais **jamais rétrécie**. Au premier script qui fabrique des clés dynamiques en boucle, la séparation « littéraux internés / calculés jamais » (§2.1) est ce qui tient — si elle se révèle insuffisante, c'est un rétrécissement de table qu'il faut, pas une borne plus grande. |
| **Le chantier DOM à quatre symptômes** (§4.5) | GC de sous-arbres orphelins + nettoyage de la table d'identifiants + appartenance à l'arbre + durée de vie des expandos. Un seul chantier, J4. **La durée de vie des enveloppes en dépend** : elle ne peut pas se corriger avant lui. |
| **`kMaxSteps`, `kSoftBytes`, `kHardBytes`, `Str::kMaxLength`, `kMaxTextContentBytes`, `kMaxScriptBytes`, `kMaxNestingDepth`, `kMaxDepth`** | **huit constantes NON MESURÉES, déclarées telles.** Aucune ne se cite comme un fait avant son relevé. |

---

## 13. La liste de vérification mécanique du jalon

Chaque ligne est une **commande**, pas une affirmation.

```
# 1. Les arêtes neuves sont DANS L'OUTIL, et l'outil est ÉPROUVÉ.
python3 tools/couches.py --essai     # rc=0, et les 8 positifs neufs ressortent
python3 tools/couches.py --strict    # rc=0

# 2. L'HERMÉTICITÉ, PAR LE COMPILATEUR (§9.2) -- la seule preuve valable.
g++ -std=c++20 -I src -MM src/web/js/*.cpp | tr ' ' '\n' | grep 'src/web/' \
  | grep -v 'src/web/js/\|src/web/engine/interrupt.hpp'                        # -> VIDE
g++ -std=c++20 -I src -MM src/web/bind/*.cpp | tr ' ' '\n' | grep 'src/web/' \
  | grep -v 'src/web/js/\|src/web/bind/\|src/web/dom/\|src/web/engine/interrupt.hpp'  # -> VIDE

# 3. AUCUN CONSTRUCTEUR GLOBAL : les deux modules sont liés DANS LE DÉMON.
nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep -E 'js|bind'    # -> VIDE

# 4. LE CONSTRUCTEUR DE PRODUCTION DE DomHost EXISTE -- la commande du §11 du
#    dossier, qui ne rendait RIEN au J2, doit rendre EXACTEMENT une ligne.
grep -rn "DomHost [a-z_]*(" src/ --include=*.cpp --include=*.hpp | grep -v "host.hpp\|host.cpp"

# 5. UN SEUL POINT DE COLLECTE, UN SEUL PILOTE, UNE SEULE POUSSÉE DE TRAME.
grep -rn "\.collect()" src/web/                        # -> 1 ligne (le safepoint)
grep -rn "js_->run_script\|js_->continue_script" src/  # -> 2 lignes, html_page.cpp, hors du switch
grep -rn "push_frame" src/                             # -> vm.cpp seul
grep -rn "web/html" src/web/bind/                      # -> RIEN

# 6. LES NOMS SONT UNIQUES (balayage.py indexe par nom NU).
grep -rn "class Parser\b\|::run(\|::layout(" src/web/js/ src/web/bind/   # -> RIEN

# 7. ATTEIGNABILITÉ -- comparer par ENSEMBLES, JAMAIS par tailles.
python3 -u tools/atteignabilite.py --travail /var/tmp/att
```

⚠️ **Sur la n° 7 : les cinq virtuelles de `DomHost` vont DISPARAÎTRE de la sortie**, parce que
leur vtable devient vivante. Le J2 a **mesuré** qu'elles y étaient, et a écrit que « le jour où
web/bind construira un DomHost, l'angle mort redeviendra réel ». **Une ligne qui disparaît de
cette sortie ne veut pas dire "c'est vivant"** — ici, exceptionnellement, elle le veut dire, mais
**pour une raison qui doit être écrite au rapport**, sinon le J4 relira ce delta et conclura de
travers.

---

## 14. ⚠️ Ce qui reste à l'arbitrage de l'utilisateur

Trois points ne sont pas à moi. Ils changent la taille du jalon, pas sa forme.

### 14.1 « ES5.1 complet » contient `RegExp`, et c'est un SECOND MOTEUR

Un compilateur d'expressions régulières, une machine de retour arrière, et un risque de déni de
service par **retour arrière catastrophique** — sur un moteur à `oom_score_adj = +500`. **Ce
n'est pas une ligne de la décision 1 : c'est peut-être un tiers du jalon.** Et
`String.prototype.replace`, `split` et `match` en dépendent, donc le reporter les reporte aussi.
Il faut le nommer explicitement **dedans ou dehors**. Mêmes questions, plus petites, pour `Date`
(UTC seul suffit, aucune base de fuseaux) et `JSON` (petit, et très utile).

**Ma recommandation : `RegExp` DEHORS au J3, `JSON` dedans, `Date` en UTC seul.** Un littéral
`/.../` devient alors une **erreur d'analyse NOMMÉE**, donc une rangée visible — jamais un
`undefined` trois lignes plus loin.

### 14.2 Les ~120 méthodes intégrées d'`Array`/`String`/`Object` — la règle, pas la liste

Chacune est de la surface qui doit avoir un appelant. **Règle que je propose, et qui vaut mieux
que d'essayer d'être exhaustif : une méthode intégrée absente doit lever un `TypeError` NOMMÉ**
(« `String.prototype.trim` n'existe pas au jalon 3 »), jamais rendre `undefined`. Elle devient
alors une **rangée visible** au lieu d'un `undefined is not a function` trois lignes plus loin —
ou pire, d'un résultat plausible et faux. C'est la même doctrine que `HostStatus::NoSuchProperty`
et que `⟨script ignoré⟩` : **un manque se déclare, il ne se tait pas.**

Corollaire à trancher : **le mode strict est parsé et IGNORÉ** au J3 (la directive est reconnue,
la sémantique n'est pas appliquée). C'est le troisième écart qui fera dire « ce site ne marche
pas » sur le web réel, et il est écrit ici plutôt que découvert au J5a.

### 14.3 Le huitième chemin de sortie : compter, ou changer le constructeur d'arbre ?

`<script>` après `</html>` ne s'exécutera **jamais**, en silence, sur le motif le plus courant du
web réel. Trois issues (§5.4). **Ma recommandation est (c) — compter au J3, corriger au J5a avec
le mode « after body »** — parce que l'issue (b) (ne plus arrêter le constructeur d'arbre sur
`</html>`) change la sortie de **milliers** de cas html5lib et ne peut pas se juger sans les
rejouer. Mais c'est un arbitrage de **fidélité au web réel contre risque de régression**, et il
appartient à l'utilisateur.

### 14.4 (mineur, mais il coûte trois lignes) Le rebouclage de `gen`

§4.4 : soit le correctif « ne pas recycler un créneau à `gen == UINT32_MAX` » entre au J3 (trois
lignes, un créneau perdu sur quatre milliards, et l'affirmation « une enveloppe périmée n'est
JAMAIS servie pour un nœud neuf » devient vraie pour toujours), soit **on retire le mot
« JAMAIS »** et on l'écrit comme une borne connue et non fermée. **Les deux sont défendables ; le
mélange ne l'est pas.**
