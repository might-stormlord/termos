// src/web/js/object.hpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>
#include "web/js/regex/regex.hpp"
#include "web/js/string.hpp"
#include "web/js/value.hpp"

namespace sshos::web::js {

// LES ATTRIBUTS D'UNE PROPRIÉTÉ (ES5.1 §8.6.1). `Accessor` : getter/setter au
// lieu de value. `Uninit` : liaison let/const dans sa zone morte temporelle.
// `Const` : liaison `const` -- l'écrire lève une TypeError, là où une liaison
// simplement non inscriptible (le nom d'une expression de fonction) ignore
// l'écriture en silence (non strict) : les deux ne se confondent pas.
enum PropFlag : uint8_t {
  kWritable = 1, kEnumerable = 2, kConfigurable = 4, kAccessor = 8, kUninit = 16, kConst = 32,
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
  // ⚠️ AUCUN MUTATEUR DU PROTOTYPE (R7) : ni setPrototypeOf ni __proto__ ne sont
  // ES5.1 (§20.3) ; Object.create pose le prototype À LA CRÉATION. Sans appelant
  // de production possible, il ne pourrait que créer un cycle que trouver() et
  // describe_exception() parcourraient sans fin.
  [[nodiscard]] Obj* prototype() const { return proto_; }
  [[nodiscard]] bool extensible() const { return extensible_; }
  // Appelants : Object.preventExtensions, seal, freeze (natives_object.cpp).
  void prevent_extensions();   // compte l'époque Debug (object.cpp)

  // RECHERCHE DE PROPRIÉTÉ PROPRE. Par pointeur si les deux clés sont
  // internées, par contenu sinon -- les clés CALCULÉES ne sont jamais
  // internées (§7.1 : sinon `o[String(i)]` en boucle fait grossir la table
  // d'internement dans un tas plafonné).
  [[nodiscard]] Property* find_own(const Str* key);
  [[nodiscard]] const Property* find_own(const Str* key) const;
  // FAUX = plafond du tas, ou kMaxOwnProperties, ou objet non extensible.
  // ⚠️ NE VÉRIFIE PAS L'UNICITÉ de la clé : l'appelant a fait find_own().
  [[nodiscard]] bool add_own(Heap& h, Str* key, Value v, uint8_t flags);
  [[nodiscard]] bool add_accessor(Heap& h, Str* key, Value getter, Value setter, uint8_t flags);
  [[nodiscard]] bool remove_own(const Str* key);   // faux si absente ou non configurable
  // LA PLACE DE `n` PROPRIÉTÉS DE PLUS, CHARGÉE AU TAS : après un vrai, les
  // `n` add_own suivants ne peuvent plus échouer faute de tas (seulement sur
  // kMaxOwnProperties ou un objet non extensible). Croissance GÉOMÉTRIQUE --
  // une réserve exacte par appel serait quadratique sur des appels répétés.
  // Faux au plafond, et l'objet reste tel quel (sa capacité a pu grossir,
  // chargée : rien de visible). Appelant : Vm::remonter(), qui alloue tout
  // AVANT sa première liaison pour qu'un refus se rejoue (§9.2).
  [[nodiscard]] bool reserve_own(Heap& h, size_t n);
  [[nodiscard]] size_t own_count() const { return props_.size(); }
  [[nodiscard]] const Property& own_at(size_t i) const { return props_[i]; }   // ORDRE D'INSERTION
  // LA SEULE ÉCRITURE D'UN NATIF SUR UNE PROPRIÉTÉ EXISTANTE de ses attributs
  // (Global Constraints : jamais un champ) ; `p` appartient à CET objet. Appelle
  // Heap::note_write(this) : l'époque Debug la compte (R6).
  void set_own_attributes(Property* p, uint8_t flags, Value value, Value getter, Value setter);
  // LA SEULE ÉCRITURE D'UN NATIF SUR LA VALEUR d'une propriété de données
  // EXISTANTE (Global Constraints : jamais un champ) ; `p` appartient à CET objet.
  // Appelle Heap::note_write(this) : l'époque Debug la compte (R6). Ignore
  // `writable` : c'est une écriture INTERNE (la `length` d'une intégrée).
  // Premier appelant de production : %Install (natives_intrinsics.cpp, 12a).
  void set_own_value(Property* p, Value v);
  // LES CLÉS PROPRES DANS L'ORDRE D'ÉNUMÉRATION (Object.keys, getOwnPropertyNames,
  // for-in) : les clés d'INDICE de props_ en ordre NUMÉRIQUE croissant, puis les
  // autres en ordre d'insertion (le comportement des navigateurs ; ES5.1 se tait,
  // §20.2). Des positions dans props_. `nb_indices` (sortie) : le nombre de clés
  // d'indice EN TÊTE du vecteur -- le POINT DE COUPURE. Les propriétés VIRTUELLES
  // (partie dense d'un Arr, `length`, indices d'une Box String) n'y sont pas :
  // l'appelant met les indices virtuels EN TÊTE, puis les `nb_indices` premières
  // positions, puis `length` (getOwnPropertyNames), puis le reste.
  // ⚠️ Le vecteur rendu est un TEMPORAIRE de l'opération, non chargé (comme les
  // clés de remove_index) : borné par kMaxOwnProperties.
  [[nodiscard]] std::vector<uint32_t> own_keys_in_order(size_t& nb_indices) const;
  // props_ PORTE UNE CLÉ D'INDICE (inserer() la relève -- push_property ET
  // reinserer, dont despecialiser ; remove_own, Arr::set_length et la réabsorption
  // la remettent à faux quand la DERNIÈRE s'en va : EXACT depuis 12c, m2 de la
  // revue de 12b -- un tableau qui a porté une clé d'indice retrouve le chemin
  // rapide une fois vidé). Le chemin rapide d'ajout d'op_elem et celui d'ecrire()
  // l'exigent FAUX sur chaque objet de la chaîne de prototypes : ES5.1 §8.12.5
  // consulte [[GetProperty]] sur TOUTE la chaîne -- un mutateur d'indice posé sur
  // Array.prototype doit être appelé (décision contestée n° 4). Les indices
  // VIRTUELS (partie dense d'un Arr, unités d'une Box String) n'y sont pas :
  // l'appelant les regarde lui-même (vm.cpp, chaine_porte_un_indice).
  [[nodiscard]] bool has_index_keys() const { return indices_; }

  static constexpr size_t kMaxOwnProperties = 1u << 20;
  // SEUIL DE L'INDEX (§21 de la spec) : au-delà, une table de hachage ouverte
  // double le vecteur. Sans lui, `for (i=0;i<1e5;i++) o['k'+i]=1` est
  // quadratique. L'anticiper coûte vingt lignes ; le découvrir coûte une tâche.
  static constexpr size_t kIndexThreshold = 8;

 protected:
  Obj(CellKind k, Obj* proto) : Cell(k), proto_(proto) {}
  ~Obj() = default;

  // ⚠️ PROTÉGÉS ET NON PRIVÉS (défaut du brief : Arr::put_index/set_length lisent
  // et réécrivent props_ et appellent reindex(), ce qu'un membre privé de Obj
  // refuse à la classe dérivée).
  void reindex();
  [[nodiscard]] bool push_property(Heap& h, const Property& p);
  // Ajout INTERNE, qui IGNORE `extensible_` : re-clé d'une partie dense
  // (remove_index, despecialiser) -- la propriété existait déjà, sous une autre
  // forme. ⚠️ PROTÉGÉ et non privé (le brief le voulait privé) : ses deux
  // appelants sont des membres d'Arr, la classe dérivée.
  [[nodiscard]] bool reinserer(Heap& h, Str* key, Value v, uint8_t flags);
  // has_index_keys() recalculé sur props_ (m2) : après un retrait qui a pu ôter
  // la dernière clé d'indice (remove_own, Arr::set_length). O(props_).
  void recompter_indices();
  // find_own par le TEXTE d'une clé, sans fabriquer de Str (la réabsorption cherche
  // ses clés décimales dans un tampon de pile) : par l'index si props_ en a un.
  [[nodiscard]] const Property* find_own_view(std::u16string_view key) const;
  std::vector<Property> props_;
  std::vector<uint32_t> index_;   // vide sous le seuil ; sinon positions+1, 0 = libre

 private:
  friend class Heap;
  [[nodiscard]] bool inserer(Heap& h, const Property& p);   // push_property sans extensible_
  Obj* proto_;
  bool extensible_ = true;
  bool indices_ = false;   // has_index_keys()
};

// L'OBJET ORDINAIRE. Une classe à part (et pas `Obj` lui-même) pour que
// CellKind::Obj ait un type exact à détruire.
class PlainObj final : public Obj {
 private:
  friend class Heap;
  explicit PlainObj(Obj* proto) : Obj(CellKind::Obj, proto) {}
  ~PlainObj() = default;   // privé : seul Heap détruit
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
  // Écrit l'indice i ; rend faux au plafond. Maintient length_. Un ajout en
  // queue (i == dense().size()) REPREND dans la partie dense la suite des
  // propriétés ordinaires de clés i+1, i+2… (12c, reprendre_la_queue).
  [[nodiscard]] bool put_index(Heap& h, uint32_t i, Value v);
  // `a.length = n` : tronque (partie dense ET propriétés indicées >= n).
  [[nodiscard]] bool set_length(Heap& h, uint32_t n);
  // `delete a[i]` sur la partie DENSE (précondition i < dense().size()) : le
  // TROU déspécialise la queue -- les éléments i+1… deviennent des propriétés
  // ordinaires à clé décimale, la partie dense s'arrête à i. `length` ne
  // change pas. Faux au plafond du tas, ou si la queue dépasserait
  // kMaxOwnProperties -- et alors le tableau est INTACT : tout ce qui peut
  // échouer est fait avant la première copie.
  [[nodiscard]] bool remove_index(Heap& h, uint32_t i);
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
  // LES CHEMINS RAPIDES DENSES d'Array.prototype (12c, natives_intrinsics.cpp).
  // PRÉCONDITION : dense().size() == length() (aucune clé d'indice propre). Les
  // `nb` cases [debut, debut + nb) sont remplacées par `items[0..n)` ; length()
  // suit. Faux au plafond du tas -- le tableau INTACT (la capacité réservée avant
  // la première écriture). O(size) en une instruction, sans poll, borné par le
  // plafond du tas : exception à inscrire au §15.2 (tâche 17b). `items` ne pointe
  // pas dans ce tableau.
  [[nodiscard]] bool splice_dense(Heap& h, uint32_t debut, uint32_t nb, const Value* items, size_t n);
  // PRÉCONDITION de splice_dense ; compte l'époque. O(size) en une instruction,
  // sans poll, borné par le plafond du tas : exception à inscrire au §15.2 (tâche 17b).
  void reverse_dense();
  // UNE ÉCRITURE ÉPARSE vient d'avoir lieu (une clé d'indice propre allouée ou
  // réécrite) : elle crédite la reprise, et la tente si le crédit couvre props_
  // (ronde 4 de 12c, object.cpp). Appelée par put_index et par Vm::ecrire. Un refus
  // du tas laisse simplement le tableau épars.
  void crediter_la_reprise(Heap& h);

 private:
  friend class Heap;
  enum class Reprise : uint8_t { Faite, Tas };
  // put_index, ajout en queue avec des clés d'indice propres (object.cpp). Une
  // reprise est O(p) en une instruction, amortie linéaire, bornée par
  // kMaxOwnProperties : exception à inscrire au §15.2 (tâche 17b).
  // `v` : la valeur ajoutée en `debut`, puis la suite debut+1… ; nul : la suite part
  // de `debut` lui-même (une écriture éparse a crédité assez). debut == dense().size().
  [[nodiscard]] Reprise reprendre_la_queue(Heap& h, uint32_t debut, const Value* v);
  explicit Arr(Obj* proto) : Obj(CellKind::Arr, proto) {}
  ~Arr() = default;   // privé : seul Heap détruit
  // LE CRÉDIT DE REPRISE (ronde 4 de 12c ; object.cpp, au-dessus de
  // reprendre_la_queue) : kCreditParEcriture par écriture éparse (crediter_la_reprise) ;
  // chaque clé trouvée par la mesure en consomme une. JAMAIS remis à
  // zéro : c'est ce qui borne les oscillations. Saturé à 2^32 - 1.
  static constexpr uint32_t kCreditParEcriture = 4;
  std::vector<Value> dense_;
  uint32_t length_ = 0;
  uint32_t credit_ = 0;
  bool length_ecrivable_ = true;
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
  ~Env() = default;   // privé : seul Heap détruit
  EnvKind kind_;
  Obj* objet_;
  Env* parent_;
};

// LES FORMES DE FONCTION. Une forme entre avec SON producteur.
enum class FunForm : uint8_t {
  Script,        // gabarit d'un Chunk + chaîne de portée
  Intrinsic,     // reconnue par le RÉPARTITEUR, qui pousse lui-même la trame (§12.1) ;
                 // ni chunk, ni gabarit, ni portée
  Native,        // une ligne de kNatives (native.hpp) : appelée par Vm::appeler_natif,
                 // qui convertit ses opérandes AVANT (§9.5) ; ni chunk, ni gabarit, ni portée
  Bound,         // `bind` (11d, §6.2) : une cible, un `this` et des arguments liés ;
                 // DÉPLIÉE par Vm::appeler, jamais appelée elle-même
  // ForeignMethod (phase C) -- AVEC son producteur.
};
// L'ORDRE EST CELUI DU RÉPARTITEUR (Vm::appeler) ; kCount pour O6
// (Vm::intrinsic_counts_for_tests).
enum class IntrinsicId : uint8_t { Eval, Function, Call, Apply, kCount };
inline constexpr size_t kIntrinsicIdCount = static_cast<size_t>(IntrinsicId::kCount);

class Chunk;

// UNE FONCTION. Un Obj (elle porte `prototype` et toute propriété qu'un
// script lui pose) dont js_type() rend Function PAR TEST DE TYPE (§6.2).
class Fun final : public Obj {
 public:
  [[nodiscard]] FunForm form() const { return form_; }
  // PRÉCONDITION : form() == FunForm::Intrinsic.
  [[nodiscard]] IntrinsicId intrinsic() const { return intrinsic_; }
  [[nodiscard]] Chunk* chunk() const { return chunk_; }
  [[nodiscard]] uint32_t gabarit() const { return gabarit_; }
  [[nodiscard]] Env* scope() const { return scope_; }
  // FLÉCHÉE : `this` LEXICAL, capturé à la création (Closure).
  [[nodiscard]] const Value& lexical_this() const { return this_lexical_; }
  // PRÉCONDITION form() == FunForm::Native : le rang de sa ligne dans kNatives.
  [[nodiscard]] uint16_t native_index() const { return natif_; }
  // PRÉCONDITION form() == FunForm::Bound. ⚠️ JAMAIS une Bound : `bind` APLATIT
  // (ES5.1 §15.3.4.5 composé avec lui-même : cible d'origine, this d'origine,
  // arguments concaténés -- et `length` identique). Sans l'aplatissement, cent
  // mille `bind` successifs feraient un appel de cent mille dépliages.
  [[nodiscard]] Fun* bound_target() const { return cible_; }
  [[nodiscard]] const Value& bound_this() const { return this_lexical_; }   // le même champ que la fléchée
  [[nodiscard]] const std::vector<Value>& bound_args() const { return args_lies_; }
  // UNE FONCTION DE L'AMORCE POSÉE COMME CONSTRUCTEUR (%InstallCtor : Error…) :
  // kFunBuiltin lui refuse [[Construct]] sinon. Compte l'époque Debug (object.cpp).
  void mark_bootstrap_constructor();
  [[nodiscard]] bool is_bootstrap_constructor() const { return constructeur_amorce_; }

 private:
  friend class Heap;
  Fun(Obj* proto, Chunk* c, uint32_t g, Env* scope, Value this_lex)
      : Obj(CellKind::Fun, proto), form_(FunForm::Script), chunk_(c), gabarit_(g),
        scope_(scope), this_lexical_(this_lex) {}
  Fun(Obj* proto, IntrinsicId id)
      : Obj(CellKind::Fun, proto), form_(FunForm::Intrinsic), intrinsic_(id), chunk_(nullptr),
        gabarit_(0), scope_(nullptr) {}
  Fun(Obj* proto, uint16_t natif)
      : Obj(CellKind::Fun, proto), form_(FunForm::Native), natif_(natif), chunk_(nullptr),
        gabarit_(0), scope_(nullptr) {}
  Fun(Obj* proto, Fun* cible, Value this_lie)
      : Obj(CellKind::Fun, proto), form_(FunForm::Bound), chunk_(nullptr), gabarit_(0),
        scope_(nullptr), this_lexical_(this_lie), cible_(cible) {}
  ~Fun() = default;   // privé : seul Heap détruit
  FunForm form_;
  IntrinsicId intrinsic_ = IntrinsicId::Eval;
  uint16_t natif_ = 0;
  Chunk* chunk_;
  uint32_t gabarit_;
  Env* scope_;
  Value this_lexical_;
  Fun* cible_ = nullptr;
  std::vector<Value> args_lies_;   // CHARGÉ au tas à sa capacité (new_bound), déchargé par detruire()
  bool constructeur_amorce_ = false;
};

// L'OBJET `arguments` LIÉ (ES5.1 §10.6, non strict ; précision du 6 septembre
// au §20.2 de la spec). Un objet EXOTIQUE : GetProp/SetProp/DeleteProp le
// consultent EN PREMIER. Pour un indice i < mapped.size() dont le nom n'a pas
// été délié (delete, ou défini par defineProperty -- phase B), lire et écrire
// passent par la liaison `mapped[i]` du maillon `env` : `arguments[0] = 5`
// change `a`, et `a = 3` change `arguments[0]`. Le descripteur reste de
// DONNÉES, comme la norme l'exige.
//
// Ses propriétés propres sont celles d'un objet ordinaire ("0", "1"…,
// `length`, `callee`) ; pour un indice lié, la valeur de la propriété est
// PÉRIMÉE et la liaison fait foi (Vm::trouver, Vm::ecrire). `mapped_` est
// CHARGÉ au tas à sa capacité (Heap::new_arguments) et déchargé à la
// destruction ; unmap() ne change pas la capacité : la décharge reste juste.
class Args final : public Obj {
 public:
  [[nodiscard]] Env* env() const { return env_; }
  [[nodiscard]] const std::vector<Str*>& mapped() const { return mapped_; }
  void unmap(size_t i);   // compte l'époque Debug (object.cpp)
  // DÉLIER PAR NOM : la clé d'indice `key` (si c'en est une) cesse de suivre son
  // paramètre (le gel, ES5.1 §10.6 [[DefineOwnProperty]] étape 5.b.ii).
  void unmap_key(const Str* key);
 private:
  friend class Heap;
  Args(Obj* proto, Env* env) : Obj(CellKind::Args, proto), env_(env) {}
  ~Args() = default;   // privé : seul Heap détruit
  Env* env_;
  std::vector<Str*> mapped_;   // nullptr = délié
};

// ⚠️ ES5.1 §8.6.2 : [[Class]] n'est observable que par
// Object.prototype.toString (11b) ; c'est la seule raison d'être de Math et
// Json ici (un objet ordinaire porteur d'une classe).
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

// UNE EXPRESSION RÉGULIÈRE (§6.2, §11.6). Un Obj ORDINAIRE pour ses propriétés --
// source, global, ignoreCase, multiline, lastIndex sont des propriétés PROPRES de
// DONNÉES (ES5.1 §15.10.7), posées par regexp_instancier() -- plus un programme.
// ⚠️ LE PROGRAMME N'EST PAS UNE CELLULE (décision n° 3) : celui d'un LITTÉRAL
// appartient au Chunk qui l'a compilé -- la cellule l'EMPRUNTE et TRACE ce Chunk,
// sans quoi un littéral rendu par une fonction pendrait après la collecte de son
// script ; celui de `new RegExp` est POSSÉDÉ, et CHARGÉ au tas à octets().
// (`class Chunk;` est déclarée plus haut, avant Fun.)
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

}  // namespace sshos::web::js
