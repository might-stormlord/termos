// src/web/js/vm.cpp -- la machine à pile (§9 de la spec du J3).
//
// TROIS ENDROITS PORTENT UN PIÈGE, et une erreur n'y plante pas : elle REJOUE
// ou PERD un effet de bord en silence -- le point de sûreté (dispatch), l'appel
// et le retour (push_frame, op_return), et la reprise d'une instruction
// interrompue en pleine coercition (to_primitive et le registre `recu`).
//
// LA RÈGLE DU §9.4, MÉCANIQUEMENT. Une instruction qui doit exécuter du
// JavaScript (accesseur, valueOf/toString) note son ÉTAPE dans la trame,
// pousse l'appelé (RetourVers::Recu) et rend Step::Pushed ; la boucle
// rembobine son pc sur son premier octet. L'appelé rend sa valeur dans `recu`
// de la trame appelante, et l'instruction, RÉEXÉCUTÉE, reprend à son étape.
// Une valeur déjà convertie est réécrite EN PLACE dans sa case de pile : la
// pile l'enracine, et la réexécution la saute.
//
// ⚠️ UN APPEL ORDINAIRE (Call, New) N'EST PAS UN APPEL INTERNE : il pousse sa
// trame (RetourVers::Pile / Construit) et rend Step::Next -- l'appelant
// CONTINUE après son Call au retour. Rendre Pushed rembobinerait l'appelant
// sur le Call, qui serait REJOUÉ (décision du contrôleur, tâche 7).
//
// ⚠️ `Frame& f = trames_.back()` DEVIENT PENDANTE dès qu'une trame est
// poussée (le std::vector<Frame> peut réallouer) : aucun gestionnaire ne
// relit `f` après un appel qui a pu pousser.
#include "web/js/vm.hpp"

#include <algorithm>
#include <cassert>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_set>

#include "web/js/bootstrap.hpp"
#include "web/js/compiler.hpp"
#include "web/js/noms_connus.hpp"
#include "web/js/number.hpp"
#include "web/js/opcode.hpp"
#include "web/js/regexp.hpp"

namespace sshos::web::js {

namespace {

uint32_t lire_u32(const Chunk* c, uint32_t pos) {
  const uint8_t* p = c->code.data() + pos;
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
         static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}

std::u16string large(const std::string& s) { return std::u16string(s.begin(), s.end()); }

// ToNumber D'UNE PRIMITIVE. ⚠️ PRÉCONDITION : pas un objet -- ToPrimitive
// (qui peut appeler du JavaScript) est passé avant, c'est un OPCODE (§9.4).
double primitive_en_nombre(const Value& v) {
  switch (v.js_type()) {
    case Type::Undefined: return std::nan("");
    case Type::Null: return 0;
    case Type::Bool: return v.as_bool() ? 1 : 0;
    case Type::Number: return v.as_number();
    case Type::String: return texte_en_nombre(v.as_str()->view());
    case Type::Object:
    case Type::Function: break;
  }
  assert(false && "primitive_en_nombre sur un objet : ToPrimitive n'est pas passé");
  return std::nan("");
}

// Un indice de tableau : décimal canonique, < 2^32 - 1 (ES5.1 §15.4).
bool indice_de_tableau(const Str* k, uint32_t& out) {
  const size_t n = k->length();
  if (n == 0 || n > 10) return false;
  if (n > 1 && k->unit_at(0) == u'0') return false;
  uint64_t v = 0;
  for (size_t i = 0; i < n; ++i) {
    const char16_t c = k->unit_at(i);
    if (c < u'0' || c > u'9') return false;
    v = v * 10 + static_cast<uint64_t>(c - u'0');
  }
  if (v >= 4294967295ull) return false;
  out = static_cast<uint32_t>(v);
  return true;
}

bool nombre_indice(double d, uint32_t& out) {
  if (!(d >= 0 && d < 4294967295.0) || d != std::floor(d)) return false;
  out = static_cast<uint32_t>(d);
  return true;
}

// UN PORTEUR QUI EST UN PROTOTYPE : une méthode s'y trouve par la CHAÎNE du
// receveur (le refus nommé, Vm::nom_connu) ; les autres (constructeurs, Math,
// JSON, console) se reconnaissent par IDENTITÉ. Switch exhaustif : un porteur
// neuf ne compile pas sans qu'on décide.
bool porteur_est_un_prototype(Porteur p) {
  switch (p) {
    case Porteur::ObjectProto: case Porteur::FunctionProto: case Porteur::ArrayProto:
    case Porteur::StringProto: case Porteur::NumberProto: case Porteur::BooleanProto:
    case Porteur::DateProto: case Porteur::ErrorProto: case Porteur::RegExpProto:
      return true;
    case Porteur::Aucun: case Porteur::Special: case Porteur::Intrinseque: case Porteur::Global:
    case Porteur::ObjectCtor: case Porteur::ArrayCtor: case Porteur::StringCtor: case Porteur::NumberCtor:
    case Porteur::BooleanCtor: case Porteur::Math: case Porteur::Json: case Porteur::DateCtor:
    case Porteur::Console: case Porteur::kCount:
      return false;
  }
  return false;
}

// Une valeur dans un MESSAGE d'erreur (lue en données, sans appeler de JS).
std::u16string decrire(const Value& v) {
  switch (v.js_type()) {
    case Type::Undefined: return u"undefined";
    case Type::Null: return u"null";
    case Type::Bool: return v.as_bool() ? u"true" : u"false";
    case Type::Number: return nombre_en_texte(v.as_number());
    case Type::String: return u"'" + std::u16string(v.as_str()->view()) + u"'";
    case Type::Object: return u"un objet";
    case Type::Function: return u"une fonction";
  }
  return u"?";
}

bool est_fonction(const Value& v) { return v.js_type() == Type::Function; }

// LE PROTOTYPE OÙ UNE PRIMITIVE CHERCHE SES PROPRIÉTÉS, SANS ENVELOPPE (§6.2) :
// `'ab'.k`, `(3).k`, `true.k` lisent String/Number/Boolean.prototype avec
// `this` = la primitive. nullptr pour null/undefined (l'appelant a levé).
Obj* prototype_primitif(const Intrinsics& in, const Value& v) {
  if (v.is_string()) return in.string_proto;
  if (v.is_number()) return in.number_proto;
  if (v.is_bool()) return in.boolean_proto;
  return nullptr;
}

// LA CHAÎNE D'UNE Box String, ou nullptr : ses propriétés VIRTUELLES (`length`
// et les indices < length, ES5.1 §15.5.5.1-.2) en dépendent.
const Str* chaine_de_box(const Obj* o) {
  if (o == nullptr || o->cell_kind() != CellKind::Box) return nullptr;
  const Box* b = static_cast<const Box*>(o);
  return b->box_class() == BoxClass::String ? b->primitive_value().as_str() : nullptr;
}

// UN PROTOTYPE DE LA CHAÎNE PORTE-T-IL UNE CLÉ D'INDICE ? ES5.1 §8.12.4-.5 :
// [[CanPut]] et [[Put]] consultent [[GetProperty]] sur TOUTE la chaîne -- un
// mutateur d'indice hérité est appelé, une donnée héritée non inscriptible bloque
// (décision contestée n° 4). Les clés posées (has_index_keys, conservateur) ET les
// indices virtuels (partie dense d'un Arr, unités d'une Box String). Faux : un
// indice absent de l'objet n'a rien à hériter, l'ajout direct est juste.
bool chaine_porte_un_indice(const Obj* p) {
  for (; p != nullptr; p = p->prototype()) {
    if (p->has_index_keys()) return true;
    if (p->cell_kind() == CellKind::Arr && !static_cast<const Arr*>(p)->dense().empty()) return true;
    if (const Str* s = chaine_de_box(p); s != nullptr && s->length() > 0) return true;
  }
  return false;
}

// LE CONTRÔLE DE TYPE DU RECEVEUR D'UN NATIF (Verif, native.hpp) : une
// primitive du bon type, ou une Box de la bonne classe. Pur.
bool verifie(const Value& v, Verif w) {
  auto boite = [&v](BoxClass k) {
    return v.js_type() == Type::Object && v.as_obj()->cell_kind() == CellKind::Box &&
           static_cast<const Box*>(v.as_obj())->box_class() == k;
  };
  switch (w) {
    case Verif::Aucune: return true;
    case Verif::Nombre: return v.is_number() || boite(BoxClass::Number);
    case Verif::Chaine: return v.is_string() || boite(BoxClass::String);
    case Verif::Booleen: return v.is_bool() || boite(BoxClass::Boolean);
    case Verif::Date: return boite(BoxClass::Date);
    case Verif::Fonction: return est_fonction(v);
    case Verif::RegExp: return v.is_object() && v.as_obj()->cell_kind() == CellKind::Regex;
  }
  return false;
}

std::u16string nom_de_verif(Verif w) {
  switch (w) {
    case Verif::Aucune: break;
    case Verif::Nombre: return u"un nombre";
    case Verif::Chaine: return u"une chaîne";
    case Verif::Booleen: return u"un booléen";
    case Verif::Date: return u"une date";
    case Verif::Fonction: return u"une fonction";
    case Verif::RegExp: return u"une expression régulière";
  }
  return u"une valeur";
}

// « Number.prototype.toPrecision » : le porteur tel qu'un message l'affiche,
// puis le nom. Un natif sans porteur affiché (Global, Special, Intrinseque)
// garde son nom seul ; Function.prototype (Special, sans nom) a le sien.
std::u16string nom_complet(const NativeEntry& e) {
  const std::u16string_view porteur = kNomsDePorteurs[static_cast<size_t>(e.porteur)].affiche;
  if (e.id == NativeId::FunctionPrototype) return u"Function.prototype";
  if (porteur.empty()) return std::u16string(e.nom);
  return std::u16string(porteur) + u"." + std::u16string(e.nom);
}

}  // namespace

// CE QUE trouver() REND : `prop` est nul pour une propriété VIRTUELLE d'un
// tableau (`length`, case dense) ou d'une Box String (`length`, indice) --
// jamais un accesseur, jamais en zone morte. ⚠️ L'INDICE d'une Box String est
// rendu PRÉSENT SANS VALEUR (undefined) : lire() seul fabrique l'unité, au
// tas -- trouver() n'alloue jamais.
struct Vm::Trouve {
  bool present = false;
  Value valeur;
  Property* prop = nullptr;
  Obj* porteur = nullptr;
};

// --- construction --------------------------------------------------------------

// LES DEUX CONSTRUCTEURS (R3) : le même corps (construire), puis l'amorce --
// compilée ici, ou partagée. Une amorce qui ne compile pas ou qui lève est un
// DÉFAUT DE CONSTRUCTION (§12.3) : naufrage_, jamais une rangée de page.
Vm::Vm(Heap& h) : heap_(h), pile_(std::make_unique<Value[]>(kMaxStack)) {
  construire();
  if (naufrage_) return;
  amorce_propre_ = true;
  Interrupt in;
  CompileError err;
  Chunk* c = compile_bootstrap(heap_, in, err);   // NU : rien ne collecte avant executer_amorce (§9.2)
  if (c == nullptr || !executer_amorce(c)) naufrage_ = true;
}

Vm::Vm(Heap& h, Chunk* amorce) : heap_(h), pile_(std::make_unique<Value[]>(kMaxStack)) {
  construire();
  if (naufrage_) return;
  if (amorce == nullptr || !executer_amorce(amorce)) naufrage_ = true;
}

void Vm::construire() {
  heap_.add_root_source(this);
  // Tableau LOCAL, pas une table globale : aucun constructeur global (§6.3).
  const char16_t* const noms[kAtomes] = {
      u"length", u"prototype", u"constructor", u"message", u"name", u"valueOf",
      u"toString", u"lineNumber", u"undefined", u"null", u"true", u"false", u"object",
      u"boolean", u"number", u"string", u"function", u"arguments", u"callee", u"eval",
      u"value", u"writable", u"enumerable", u"configurable", u"get", u"set",
      u"lastIndex", u"source", u"global", u"ignoreCase", u"multiline", u"index", u"input"};
  for (size_t i = 0; i < kAtomes; ++i) {
    atomes_[i] = heap_.intern(noms[i]);
    if (atomes_[i] == nullptr) naufrage_ = true;
  }
  if (naufrage_) return;
  intr_.object_proto = heap_.new_object(nullptr);
  if (intr_.object_proto == nullptr) { naufrage_ = true; return; }
  // Function.prototype est « itself a Function object … returns undefined »
  // (ES5.1 §15.3.4) : un NATIF, de `length` 0 (posée dans le test ci-dessous).
  intr_.function_proto = heap_.new_native(intr_.object_proto, NativeId::FunctionPrototype);
  intr_.array_proto = heap_.new_array(intr_.object_proto);   // ES5.1 §15.4.4 : un tableau
  global_ = heap_.new_object(intr_.object_proto);
  if (intr_.function_proto == nullptr || intr_.array_proto == nullptr || global_ == nullptr ||
      !intr_.function_proto->add_own(heap_, atomes_[kLength], Value::number(0), 0)) {
    naufrage_ = true;
    return;
  }
  // LES TROIS PROTOTYPES À VALEUR PRIMITIVE (ES5.1 §15.5.4, §15.7.4,
  // §15.6.4) : ce sont eux-mêmes des objets String, Number et Boolean.
  {
    Str* vide = heap_.new_string(u"");
    if (vide == nullptr) { naufrage_ = true; return; }
    intr_.string_proto = heap_.new_box(intr_.object_proto, Value::string(vide), BoxClass::String);
    intr_.number_proto = heap_.new_box(intr_.object_proto, Value::number(0), BoxClass::Number);
    intr_.boolean_proto = heap_.new_box(intr_.object_proto, Value::boolean(false), BoxClass::Boolean);
    if (intr_.string_proto == nullptr || intr_.number_proto == nullptr || intr_.boolean_proto == nullptr) {
      naufrage_ = true;
      return;
    }
  }
  env_global_ = heap_.new_env(EnvKind::Global, global_, nullptr);
  if (env_global_ == nullptr) { naufrage_ = true; return; }
  env_lexical_ = heap_.new_env(EnvKind::Declarative, nullptr, env_global_);
  if (env_lexical_ == nullptr) { naufrage_ = true; return; }
  // `eval` (ES5.1 §15.1.2.1) : inscriptible, configurable, NON énumérable.
  // Sa `length` vaut 1 (ES5.1 §15.1.2.1), figée comme celle de toute fonction.
  intr_.eval = heap_.new_intrinsic(intr_.function_proto, IntrinsicId::Eval);
  if (intr_.eval == nullptr || !intr_.eval->add_own(heap_, atomes_[kLength], Value::number(1), 0) ||
      !global_->add_own(heap_, atomes_[kEval], Value::function(intr_.eval), kWritable | kConfigurable)) {
    naufrage_ = true;
    return;
  }
  // LES TROIS VALEURS DE L'OBJET GLOBAL (ES5.1 §15.1.1) : sans elles,
  // `undefined.x` lèverait une ReferenceError au lieu d'une TypeError, et
  // `x == undefined` ne se compilerait pas en ce qu'il veut dire. Ni
  // inscriptibles, ni énumérables, ni configurables.
  Str* nan = heap_.intern(u"NaN");
  Str* infini = heap_.intern(u"Infinity");
  if (nan == nullptr || infini == nullptr ||
      !global_->add_own(heap_, atomes_[kUndefined], Value::undefined(), 0) ||
      !global_->add_own(heap_, nan, Value::number(std::nan("")), 0) ||
      !global_->add_own(heap_, infini, Value::number(HUGE_VAL), 0)) {
    naufrage_ = true;
    return;
  }
  const char16_t* const erreurs[] = {u"Error", u"TypeError", u"RangeError", u"SyntaxError",
                                     u"ReferenceError", u"EvalError", u"URIError"};
  static_assert(std::size(erreurs) == static_cast<size_t>(ErrorKind::kCount));
  for (size_t i = 0; i < std::size(erreurs); ++i) {
    // Error.prototype hérite d'Object.prototype ; les six autres, d'Error.prototype.
    // Chacun est « itself an Error object » (ES5.1 §15.11.4) : une Box(Error).
    Obj* parent = i == 0 ? intr_.object_proto : intr_.error_proto[0];
    Box* p = heap_.new_box(parent, Value(), BoxClass::Error);
    Str* nom = heap_.new_string(erreurs[i]);
    if (p == nullptr || nom == nullptr ||
        !p->add_own(heap_, atomes_[kName], Value::string(nom), kWritable | kConfigurable)) {
      naufrage_ = true;
      return;
    }
    intr_.error_proto[i] = p;
  }
  // Error.prototype.message = "" (ES5.1 §15.11.4.3) : une erreur construite sans
  // argument n'a pas de `message` propre, elle hérite de celui-ci.
  {
    Str* vide = heap_.new_string(u"");
    if (vide == nullptr ||
        !intr_.error_proto[0]->add_own(heap_, atomes_[kMessage], Value::string(vide), kWritable | kConfigurable)) {
      naufrage_ = true;
      return;
    }
  }
  // RegExp.prototype (ES5.1 §15.10.6) : « itself a regular expression object »,
  // de motif VIDE -- source "(?:)", aucun drapeau, lastIndex 0 --, compilé ici
  // (une Interrupt locale sans source : rien ne l'arrête) et POSSÉDÉ par la cellule.
  {
    auto prog = std::make_unique<RegexProgram>();
    std::u16string erreur;
    Interrupt in;
    if (regex_compile(u"", u"", in, *prog, erreur) != RegexCompil::Ok) {
      naufrage_ = true;
      return;
    }
    intr_.regexp_proto = regexp_instancier(*this, intr_.object_proto, std::move(prog), nullptr, 0);
    if (intr_.regexp_proto == nullptr) {
      naufrage_ = true;
      return;
    }
  }
  // LES PORTEURS QUI EXISTENT DÉJÀ, AVANT L'INSTALLATEUR. ⚠️ Chaque tâche qui
  // crée un objet porteur le range ICI de même : Math (11f), Json (13),
  // DateProto (14), Console (15). Les `…Ctor` sont remplis par l'installateur.
  porteurs_[static_cast<size_t>(Porteur::Global)] = global_;
  porteurs_[static_cast<size_t>(Porteur::ObjectProto)] = intr_.object_proto;
  porteurs_[static_cast<size_t>(Porteur::FunctionProto)] = intr_.function_proto;
  porteurs_[static_cast<size_t>(Porteur::ArrayProto)] = intr_.array_proto;
  porteurs_[static_cast<size_t>(Porteur::StringProto)] = intr_.string_proto;
  porteurs_[static_cast<size_t>(Porteur::NumberProto)] = intr_.number_proto;
  porteurs_[static_cast<size_t>(Porteur::BooleanProto)] = intr_.boolean_proto;
  porteurs_[static_cast<size_t>(Porteur::ErrorProto)] = intr_.error_proto[0];
  porteurs_[static_cast<size_t>(Porteur::RegExpProto)] = intr_.regexp_proto;
  // `Math` (ES5.1 §15.8) : un objet ordinaire de classe Math, posé sur le global -- inscriptible,
  // configurable, non énumérable (§15, introduction). Ses fonctions et constantes viennent de l'installateur.
  {
    Box* math = heap_.new_box(intr_.object_proto, Value(), BoxClass::Math);
    Str* nom = heap_.intern(u"Math");
    if (math == nullptr || nom == nullptr || !global_->add_own(heap_, nom, Value::object(math), kWritable | kConfigurable)) {
      naufrage_ = true;
      return;
    }
    porteurs_[static_cast<size_t>(Porteur::Math)] = math;
  }
  // `JSON` (ES5.1 §15.12) : de même, un objet ordinaire de classe JSON. parse et stringify viennent
  // de l'amorce (builtins_boot.cpp) : ils exécutent du JavaScript (le réviseur, toJSON, le remplaçant).
  {
    Box* json = heap_.new_box(intr_.object_proto, Value(), BoxClass::Json);
    Str* nom = heap_.intern(u"JSON");
    if (json == nullptr || nom == nullptr || !global_->add_own(heap_, nom, Value::object(json), kWritable | kConfigurable)) {
      naufrage_ = true;
      return;
    }
    porteurs_[static_cast<size_t>(Porteur::Json)] = json;
  }
  if (!installer_natifs()) {
    naufrage_ = true;
    return;
  }
  // LES INTRINSÈQUES DE Function (§12.1) : `call` (length 1) et `apply` (length
  // 2) sur Function.prototype, `Function` (length 1) sur le global -- inscriptibles,
  // configurables, non énumérables (ES5.1 §15, introduction). `Function.prototype`
  // ni inscriptible, ni énumérable, ni configurable (§15.3.3.1) ;
  // `Function.prototype.constructor` = Function (§15.3.4.1).
  {
    Fun* call = heap_.new_intrinsic(intr_.function_proto, IntrinsicId::Call);
    Fun* apply = heap_.new_intrinsic(intr_.function_proto, IntrinsicId::Apply);
    Fun* ctor = heap_.new_intrinsic(intr_.function_proto, IntrinsicId::Function);
    Str* n_call = heap_.intern(u"call");
    Str* n_apply = heap_.intern(u"apply");
    Str* n_function = heap_.intern(u"Function");
    if (call == nullptr || apply == nullptr || ctor == nullptr || n_call == nullptr || n_apply == nullptr ||
        n_function == nullptr || !call->add_own(heap_, atomes_[kLength], Value::number(1), 0) ||
        !apply->add_own(heap_, atomes_[kLength], Value::number(2), 0) ||
        !ctor->add_own(heap_, atomes_[kLength], Value::number(1), 0) ||
        !ctor->add_own(heap_, atomes_[kPrototype], objet(intr_.function_proto), 0) ||
        !intr_.function_proto->add_own(heap_, atomes_[kConstructor], Value::function(ctor), kWritable | kConfigurable) ||
        !intr_.function_proto->add_own(heap_, n_call, Value::function(call), kWritable | kConfigurable) ||
        !intr_.function_proto->add_own(heap_, n_apply, Value::function(apply), kWritable | kConfigurable) ||
        !global_->add_own(heap_, n_function, Value::function(ctor), kWritable | kConfigurable)) {
      naufrage_ = true;
      return;
    }
  }
  // LE CODE DU TREMPLIN : [Tremplin][Return], un gabarit vide (entrée 0).
  tremplin_ = heap_.new_chunk({static_cast<uint8_t>(Op::Tremplin), static_cast<uint8_t>(Op::Return)}, {},
                              {FunctionTemplate{}}, {});
  if (tremplin_ == nullptr) naufrage_ = true;
}

// L'INSTALLATEUR (§9.5) : une Fun par ligne de kNatives posée quelque part,
// sa `length` (ni inscriptible, ni énumérable, ni configurable, §12.9), et la
// propriété sur son porteur -- inscriptible, configurable, NON énumérable
// (ES5.1 §15, introduction). Un constructeur (`definit`) devient le porteur de
// ses statiques, et le lien constructeur <-> prototype est posé
// (kLiensDeConstructeurs). ⚠️ « Allouer d'abord » ne s'impose pas ici : le
// constructeur de la Vm n'est pas une instruction, un échec rend la Vm
// naufragée (tout eval() avorte).
bool Vm::installer_natifs() {
  for (const NativeEntry& e : kNatives) {
    if (e.porteur == Porteur::Intrinseque) {
      // UNE INTRINSÈQUE DE L'AMORCE : une Fun, posée NULLE PART (§12.4) --
      // Op::CallIntrinsic la trouve par son NativeId.
      Fun* f = heap_.new_native(intr_.function_proto, e.id);
      if (f == nullptr) return false;
      intrinseques_amorce_[static_cast<size_t>(e.id)] = f;
      continue;
    }
    if (e.porteur == Porteur::Aucun || e.porteur == Porteur::Special) continue;
    Obj* porteur = porteurs_[static_cast<size_t>(e.porteur)];
    assert(porteur != nullptr && "un porteur rangé APRÈS installer_natifs()");
    Fun* f = heap_.new_native(intr_.function_proto, e.id);
    Str* nom = heap_.intern(e.nom);
    if (f == nullptr || nom == nullptr ||
        !f->add_own(heap_, atomes_[kLength], Value::number(e.arite), 0))
      return false;
    assert(porteur->find_own(nom) == nullptr && "deux natifs sous le même nom");
    if (!porteur->add_own(heap_, nom, Value::function(f), kWritable | kConfigurable)) return false;
    if (e.definit == Porteur::Aucun) continue;
    porteurs_[static_cast<size_t>(e.definit)] = f;
    for (const LienDeConstructeur& l : kLiensDeConstructeurs) {
      if (l.ctor != e.definit) continue;
      Obj* proto = porteurs_[static_cast<size_t>(l.proto)];
      assert(proto != nullptr);
      if (!f->add_own(heap_, atomes_[kPrototype], objet(proto), 0) ||
          !proto->add_own(heap_, atomes_[kConstructor], Value::function(f), kWritable | kConfigurable))
        return false;
    }
  }
  // LES CONSTANTES (kConstantes) : après les natifs, quand tous les porteurs existent ; drapeaux 0.
  for (const Constante& c : kConstantes) {
    Obj* porteur = porteurs_[static_cast<size_t>(c.porteur)];
    assert(porteur != nullptr && "une constante sur un porteur absent");
    Str* nom = heap_.intern(c.nom);
    if (nom == nullptr || !porteur->add_own(heap_, nom, Value::number(c.valeur), 0)) return false;
  }
  return true;
}

Vm::~Vm() { heap_.remove_root_source(this); }

void Vm::trace_roots(Tracer& t) {
  for (uint32_t i = 0; i < sp_; ++i) t.trace(pile_[i]);
  for (const Frame& f : trames_) {
    t.trace(f.chunk);
    t.trace(f.env);
    t.trace(f.env_variables);
    t.trace(f.this_v);
    t.trace(f.callee);
    t.trace(f.recu);
    t.trace(f.completion);
  }
  t.trace(exception_);
  for (const Gestionnaire& g : gestionnaires_) t.trace(g.env);
  t.trace(resultat_);
  t.trace(global_);
  t.trace(env_global_);
  t.trace(env_lexical_);
  t.trace(intr_.eval);
  t.trace(intr_.object_proto);
  t.trace(intr_.function_proto);
  t.trace(intr_.array_proto);
  t.trace(intr_.string_proto);
  t.trace(intr_.number_proto);
  t.trace(intr_.boolean_proto);
  t.trace(intr_.regexp_proto);
  for (Obj* p : intr_.error_proto) t.trace(p);
  for (Obj* p : porteurs_) t.trace(p);
  t.trace(programme_);
  t.trace(tremplin_);
  t.trace(amorce_);
  t.trace(aide_tableau_);
  for (Fun* f : intrinseques_amorce_) t.trace(f);
  for (Str* a : atomes_) t.trace(a);
}

void Vm::abandon() {
  rejeu_ = false;
  trames_.clear();
  sp_ = 0;
  gestionnaires_.clear();
  exception_ = Value();
  programme_ = nullptr;
}

Value Vm::objet(Obj* o) const {
  if (o->cell_kind() == CellKind::Fun) return Value::function(static_cast<Fun*>(o));
  return Value::object(o);
}

Value Vm::make_error(ErrorKind k, std::u16string_view message) {
  if (naufrage_) return Value();
  Box* o = heap_.new_box(intr_.error_proto[static_cast<size_t>(k)], Value(), BoxClass::Error);
  if (o == nullptr) return Value();
  Str* m = heap_.new_string(message);
  if (m == nullptr || !o->add_own(heap_, atomes_[kMessage], Value::string(m), kWritable | kConfigurable))
    return Value();
  return Value::object(o);
}

// --- eval, resume --------------------------------------------------------------

// LE SECOND POINT DE COLLECTE, CÔTÉ MACHINE (§10.4 bis) : HORS de dispatch()
// seulement -- Heap::Execution le vérifie, la collecte refuserait dessous.
// Un seul site d'appel, pour que la commande n° 5 du §25.3 compte les
// appelants de production et non les usages : eval() s'en sert avant de
// compiler, puis pour recompiler ou rejouer la remontée après un refus.
void Vm::collecter_au_repos() { (void)heap_.collect_when_idle(); }

Completion Vm::eval(std::u16string_view source, Interrupt& in) {
  if (in_flight()) abandon();
  if (naufrage_) return Completion{Completion::Kind::Abort, Value(), AbortCause::Heap};
  // LE SECOND APPELANT DE PRODUCTION DE collect_when_idle() (§10.4 bis).
  // La compilation alloue AVANT la première instruction, donc avant le point
  // de sûreté : sans cette ligne, un Abort(Heap) laissait le tas plein et
  // CHAQUE eval() suivant avortait à la compilation (revue finale, I2). Sûr :
  // rien ne s'exécute ici (abandon() vient de vider la pile et les trames),
  // et Heap::Execution le vérifie -- la collecte refuserait sous dispatch().
  if (heap_.pressure()) collecter_au_repos();
  CompileError err;
  Chunk* c = Compiler::compile(heap_, source, CompileMode::Program, in, err);
  if (c == nullptr && err.heap && heap_.pressure()) {
    // COLLECTER ET RECOMPILER, UNE FOIS (§9.2) : le refus a posé la pression,
    // mais le seuil réarmé a pu laisser des déchets sous lui. La compilation
    // n'a aucun effet observable ; rien n'est en vol (abandon() ci-dessus).
    collecter_au_repos();
    err = CompileError{};
    c = Compiler::compile(heap_, source, CompileMode::Program, in, err);
  }
  if (c == nullptr) {
    // Une compilation n'est PAS reprenable (§8) : rien n'est en vol.
    if (err.interrupted) return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None};
    // Le tas a manqué : Abort(Heap), comme à l'exécution (§19.1, décision 3).
    if (err.heap) return Completion{Completion::Kind::Abort, Value(), AbortCause::Heap};
    const Value e = make_error(ErrorKind::SyntaxError, err.message);
    if (e.is_undefined() ||
        !e.as_obj()->add_own(heap_, atomes_[kLineNumber], Value::number(err.line), kWritable | kConfigurable))
      return Completion{Completion::Kind::Abort, Value(), AbortCause::Heap};
    return Completion{Completion::Kind::Throw, e, AbortCause::None};
  }
  return lancer_programme(c, in);
}

// L'AMORCE (§12.3) : son programme, exécuté une fois DANS le constructeur, sous
// une Interrupt locale qui ne s'arrête jamais (aucune source) -- le plafond de
// pas (kMaxSteps) borne seul. Le Chunk reste tenu par amorce_ (TRACÉ).
bool Vm::executer_amorce(Chunk* c) {
  amorce_ = c;
  Interrupt in;
  const Completion r = lancer_programme(c, in);
  return r.kind == Completion::Kind::Normal;
}

Completion Vm::lancer_programme(Chunk* c, Interrupt& in) {
  steps_ = 0;
  cause_ = AbortCause::None;
  resultat_ = Value();
  programme_ = c;   // ENRACINÉ avant toute instruction (compiler.hpp)
  {
    // Les refus de redéclaration d'abord, TOUS, avant de rien poser : un
    // script refusé ne laisse aucune liaison derrière lui.
    rejeu_ = false;
    Step st = verifier_couche_lexicale(c, true);
    if (st == Step::Next) st = remonter(c, env_global_, env_lexical_, false);
    if (st == Step::Retry) {
      // Refusé AVANT toute liaison (refus_du_tas()) : HORS de dispatch(), le
      // point de collecte est collect_when_idle() -- `c` est enraciné par
      // programme_. Un second refus rend Aborted (rejeu_).
      collecter_au_repos();
      st = verifier_couche_lexicale(c, true);
      if (st == Step::Next) st = remonter(c, env_global_, env_lexical_, false);
    }
    rejeu_ = false;   // la première instruction a droit à son propre rejeu
    if (st != Step::Next) {
      programme_ = nullptr;
      return conclure(st);   // Threw (SyntaxError, étape 5.e) ou Aborted (tas)
    }
  }
  Frame f;
  f.chunk = c;
  f.pc = c->gabarits[0].entree;
  // Le code du programme tourne DANS le maillon lexical partagé : ses
  // let/const de tête y sont posés par DeclLexical ; ses `var` sont sur le
  // global (env_variables).
  f.env = env_lexical_;
  f.env_variables = env_global_;
  f.this_v = Value::object(global_);
  f.retour = RetourVers::Fin;
  f.base_pile = 0;
  sp_ = 0;
  trames_.push_back(f);
  return conclure(dispatch(in));
}

Completion Vm::resume(Interrupt& in) {
  if (!in_flight()) return Completion{};
  return conclure(dispatch(in));
}

Completion Vm::conclure(Step st) {
  switch (st) {
    case Step::Returned: {
      Completion c{Completion::Kind::Normal, resultat_, AbortCause::None};
      resultat_ = Value();
      programme_ = nullptr;
      return c;
    }
    case Step::Threw: {
      Completion c{Completion::Kind::Throw, exception_, AbortCause::None};
      abandon();
      return c;
    }
    case Step::Interrupted:
      return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None};   // RESTE en vol
    case Step::Aborted: {
      Completion c{Completion::Kind::Abort, Value(), cause_};
      abandon();
      return c;
    }
    case Step::Next:
    case Step::Pushed:
    case Step::Retry: break;   // dispatch() les absorbe ; eval() absorbe Retry avant
  }
  assert(false && "dispatch() ne rend ni Next, ni Pushed, ni Retry");
  abandon();
  return Completion{Completion::Kind::Abort, Value(), AbortCause::None};
}

// LA REMONTÉE (ES5.1 §10.5) d'un code global ou d'eval : fonctions d'abord,
// puis les `var` absentes. Dans l'objet GLOBAL, une `var` héritée n'est pas
// redéclarée (chaîne de prototypes comprise) ; dans un maillon DÉCLARATIF
// (l'appelant d'un eval direct dans une fonction), seule la liaison propre
// compte. Liaisons NON configurables, sauf pour le code d'eval (étape 2 :
// `eval("var z"); delete z` rend vrai).
//
// ⚠️ EN DEUX TEMPS, POUR QU'UN REFUS DU TAS SE REJOUE (§9.2) : d'abord TOUT
// ce qui alloue -- les fermetures, puis la place des liaisons à venir sur
// `cible`, chargée --, et seulement ensuite les liaisons, qui ne peuvent
// plus manquer de tas. Un refus du premier temps n'a rien écrit : Retry. Le
// second temps n'échoue plus que sur kMaxOwnProperties ou sur un objet non
// extensible (inatteignable en phase A), et la TypeError de l'étape 5.e
// peut tomber APRÈS des liaisons faites : ces deux sorties avortent sans
// rejeu (tas_epuise(), lever_apres_effet()) -- exceptions nommées au §9.2.
Step Vm::remonter(Chunk* c, Env* variables, Env* portee, bool configurable) {
  const FunctionTemplate& g = c->gabarits[0];
  const uint8_t donnee = kWritable | kEnumerable;
  const uint8_t liaison = static_cast<uint8_t>(donnee | (configurable ? kConfigurable : 0));
  Obj* cible = variables->object();
  // Le maillon variable n'est jamais un `with` : c'est le global ou celui d'une fonction.
  const bool objet = variables->env_kind() == EnvKind::Global;
  // PREMIER TEMPS. Les fermetures ne sont tenues que par ce vecteur C++ : aucune
  // collecte dans une instruction (§9.2), ni entre ces deux temps.
  std::vector<Fun*> fns;
  fns.reserve(g.fonctions.size());
  for (uint32_t gi : g.fonctions) {
    Fun* fn = creer_fonction(c, gi, portee, Value());
    if (fn == nullptr) return refus_du_tas();
    fns.push_back(fn);
  }
  if (!cible->reserve_own(heap_, g.fonctions.size() + g.vars.size())) return refus_du_tas();
  // SECOND TEMPS : les liaisons.
  bool lie = false;   // une liaison a été écrite : plus de rejeu possible
  for (size_t n = 0; n < fns.size(); ++n) {
    Fun* fn = fns[n];
    Str* nom = c->gabarits[g.fonctions[n]].nom;
    if (!objet) {
      if (Property* p = cible->find_own(nom)) {
        if (p->flags & kWritable) {   // SetMutableBinding
          Heap::note_write(cible);
          p->value = Value::function(fn);
        }
      } else if (!cible->add_own(heap_, nom, Value::function(fn), liaison)) {
        return tas_epuise();
      }
      lie = true;
      continue;
    }
    const Trouve t = trouver(cible, nom, true);   // [[GetProperty]] : prototypes compris
    if (t.present && t.prop != nullptr && !(t.prop->flags & kConfigurable)) {
      // ÉTAPE 5.e : non configurable -- seule une donnée inscriptible ET
      // énumérable se laisse redéclarer (sa valeur change, ses attributs non).
      // `function undefined(){}` lève ici : undefined n'a aucun attribut.
      if ((t.prop->flags & kAccessor) || (t.prop->flags & donnee) != donnee) {
        const std::u16string m = u"la fonction " + std::u16string(nom->view()) +
                                 u" ne peut pas remplacer une propriété globale non configurable";
        return lie ? lever_apres_effet(ErrorKind::TypeError, m) : lever(ErrorKind::TypeError, m);
      }
      if (t.porteur == cible) {
        Heap::note_write(cible);
        t.prop->value = Value::function(fn);
        lie = true;
        continue;
      }
      // HÉRITÉE (12b, le report de la phase A) : l'étape 5.e ne définit rien
      // (existingProp n'est pas configurable, mais inscriptible et énumérable),
      // puis SetMutableBinding fait un [[Put]] sur l'objet global (§10.2.1.2.3) --
      // qui crée une propriété PROPRE {inscriptible, énumérable, CONFIGURABLE}
      // (§8.12.5 étape 6), et non la liaison non configurable d'un script.
      if (!cible->add_own(heap_, nom, Value::function(fn), kDefaultData)) return tas_epuise();
      lie = true;
      continue;
    }
    // Absente, configurable (propre ou héritée), ou héritée inscriptible : la
    // propriété PROPRE devient {inscriptible, énumérable, configurable selon
    // le code} -- NON configurable pour un script.
    if (t.present && t.porteur == cible && t.prop != nullptr) {
      Heap::note_write(cible);
      t.prop->value = Value::function(fn);
      t.prop->getter = t.prop->setter = Value();
      t.prop->flags = liaison;
    } else if (!cible->add_own(heap_, nom, Value::function(fn), liaison)) {
      return tas_epuise();
    }
    lie = true;
  }
  for (Str* nom : g.vars) {
    if (objet ? trouver(cible, nom, true).present : cible->find_own(nom) != nullptr) continue;
    if (!cible->add_own(heap_, nom, Value(), liaison)) return tas_epuise();
  }
  return Step::Next;
}

// LE MAILLON LEXICAL DU PROGRAMME, ses refus (décision du contrôleur ; c'est
// aussi ES2015 §15.1.11, GlobalDeclarationInstantiation) -- TOUS vérifiés
// AVANT que rien ne soit posé :
//   - un let/const de tête déjà présent dans le maillon lexical, ou propriété
//     globale NON configurable (une `var`, une fonction, `undefined`…), ou
//     homonyme d'une `var`/fonction du même script, ou en double ;
//   - une `var`/fonction homonyme d'une lexicale du maillon.
// Une globale IMPLICITE (configurable) se laisse masquer, comme ailleurs.
// Les let/const de tête se lisent dans le CODE : le compilateur émet leurs
// DeclLexical en tête, avant toute autre instruction (compiler.cpp).
Step Vm::verifier_couche_lexicale(Chunk* c, bool programme) {
  const FunctionTemplate& g = c->gabarits[0];
  Obj* couche = env_lexical_->object();
  auto refus = [this](const Str* nom) {
    return lever(ErrorKind::SyntaxError, u"`" + std::u16string(nom->view()) + u"` est déjà déclaré");
  };
  if (programme) {
    std::vector<Str*> tete;
    for (uint32_t pc = g.entree; pc < c->code.size() && static_cast<Op>(c->code[pc]) == Op::DeclLexical;
         pc += static_cast<uint32_t>(op_length(Op::DeclLexical)))
      tete.push_back(c->constantes[lire_u32(c, pc + 1)].as_str());
    for (size_t i = 0; i < tete.size(); ++i) {
      Str* x = tete[i];
      for (size_t j = 0; j < i; ++j)
        if (tete[j] == x) return refus(x);   // internés : le pointeur suffit
      if (couche->find_own(x) != nullptr) return refus(x);
      const Property* p = global_->find_own(x);
      if (p != nullptr && !(p->flags & kConfigurable)) return refus(x);
      for (Str* v : g.vars)
        if (v == x) return refus(x);
      for (uint32_t gi : g.fonctions)
        if (c->gabarits[gi].nom == x) return refus(x);
    }
  }
  for (Str* v : g.vars)
    if (couche->find_own(v) != nullptr) return refus(v);
  for (uint32_t gi : g.fonctions)
    if (couche->find_own(c->gabarits[gi].nom) != nullptr) return refus(c->gabarits[gi].nom);
  return Step::Next;
}

// --- le point de sûreté --------------------------------------------------------

// LE POINT DE SÛRETÉ -- LE SEUL DE L'EXÉCUTION (§9.2).
Step Vm::dispatch(Interrupt& in) {
  Heap::Execution ex(heap_);       // collect_when_idle() refuse pendant ce temps
  interruption_ = &in;             // la compilation d'un eval la consulte
  // ... et JAMAIS au-delà : `in` appartient à l'appelant de eval()/resume(),
  // et un pointeur laissé ici pendrait dès son retour (revue finale, m).
  struct Oubli {
    Interrupt*& p;
    ~Oubli() { p = nullptr; }
  } oubli{interruption_};
  for (;;) {
    in.poll();
    ++safepoints_;
    if (heap_.pressure()) heap_.collect_garbage();   // AVANT le test d'arrêt : un
    if (in.stopped()) return Step::Interrupted;      // script coupé laisse un tas propre
    if (++steps_ > max_steps_) {
      cause_ = AbortCause::Steps;
      return Step::Aborted;
    }
    Frame& f = trames_.back();
    const uint32_t pc_instr = f.pc;
    assert(pc_instr < f.chunk->code.size());
    const Op op = static_cast<Op>(f.chunk->code[f.pc]);
    f.pc += static_cast<uint32_t>(op_length(op));
    ip_ = pc_instr;
#ifndef NDEBUG
    const size_t trames_avant = trames_.size(), gestionnaires_avant = gestionnaires_.size();
    const uint32_t sp_avant = sp_;
    const Value exception_avant = exception_;
    const Env* env_avant = trames_.back().env;
    // Identité : même type et même cellule (SameValue pour un nombre : NaN égal à lui-même).
    const auto meme_valeur = [](const Value& x, const Value& y) {
      if (x.js_type() != y.js_type()) return false;
      if (x.as_cell() != nullptr) return x.as_cell() == y.as_cell();
      return same_value(x, y);
    };
    // L'ÉPOQUE (R6, heap.hpp) : une cellule née APRÈS cette marque est neuve ;
    // une écriture sur une plus ancienne fait bouger l'époque.
    Heap::mark_instruction_start();
    const uint64_t epoque_avant = Heap::write_epoch();
#endif
    const Step st = executer(op);
    if (st != Step::Retry) rejeu_ = false;   // une instruction neuve a droit à son rejeu
    switch (st) {
      case Step::Retry:
        // RIEN DE VISIBLE N'A EU LIEU (refus_du_tas()) : ni trame poussée ou
        // dépilée, ni gestionnaire, ni pile sous les opérandes. La MÊME
        // instruction, après le point de sûreté -- qui collecte, le refus
        // ayant posé la pression. ⚠️ PAS de `etape = 0` : une instruction à
        // étapes reprend où elle en était (ses conversions sont déjà écrites
        // EN PLACE dans ses cases, et to_primitive() a rendu `recu`).
        assert(trames_.size() == trames_avant && gestionnaires_.size() == gestionnaires_avant &&
               sp_ == sp_avant && "Retry après un effet visible");
        assert(meme_valeur(exception_, exception_avant) && "Retry : exception_ modifiée");
        assert(trames_.back().env == env_avant && "Retry : l'environnement de la trame a changé");
        // ALLOUER D'ABORD, ÉCRIRE ENSUITE (R6) : aucun mutateur n'a touché un
        // objet qui existait avant l'instruction -- sinon le rejeu le REJOUERAIT.
        assert(Heap::write_epoch() == epoque_avant && "Retry après une écriture sur un objet préexistant");
        trames_.back().pc = pc_instr;
        break;
      case Step::Next:
        trames_.back().etape = 0;   // ⚠️ trames_.back() : `f` peut avoir été poussée/dépilée
        break;
      case Step::Pushed:
        // L'instruction qui a poussé RÉEXÉCUTERA : rembobiner la trame APPELANTE
        // (l'avant-dernière désormais) sur le premier octet de l'instruction.
        trames_[trames_.size() - 2].pc = pc_instr;
        break;
      case Step::Returned:
        // ⚠️ PAS de `etape = 0` : l'appelant d'un appel INTERNE réexécute son
        // instruction avec son étape INTACTE (le seul cas où elle survit).
        if (trames_.empty()) return Step::Returned;  // la trame Fin est partie
        break;
      case Step::Threw:
        // Rattrapée : la boucle CONTINUE au catch (ou à la copie
        // exceptionnelle d'un finally) ; sinon elle remonte à eval().
        if (!rattraper()) return Step::Threw;
        break;
      case Step::Interrupted:
      case Step::Aborted:
        if (!trames_.empty()) trames_.back().pc = pc_instr;   // reprendre ICI
        return st;
    }
  }
}

// --- l'appel et le retour ------------------------------------------------------

// L'APPEL. `argv` est l'indice de la PREMIÈRE case d'argument dans la pile.
Vm::Empile Vm::push_frame(Fun* f, Value this_v, uint32_t argv, uint32_t argc, RetourVers retour,
                          uint32_t dest) {
  if (trames_.size() >= kMaxStack / 2 || sp_ + 64 >= kMaxStack) return Empile::Profondeur;
  Chunk* ch = f->chunk();
  const FunctionTemplate& g = ch->gabarits[f->gabarit()];
  // LE `this` DE LA TRAME (ES5.1 §10.4.3, code NON strict -- le seul, §5.3) :
  // null/undefined -> le global ; une primitive est ENVELOPPÉE (étape 3) ;
  // une fléchée garde son `this` lexical. L'enveloppe est la PREMIÈRE
  // allocation : un refus ne laisse rien de poussé (rejouable).
  Value this_trame = this_v;
  if (g.flags & kFunArrow) {
    this_trame = f->lexical_this();
  } else if (g.flags & kFunBuiltin) {
    // UNE INTÉGRÉE DE L'AMORCE n'est pas du « code de fonction » (§10.4.3) :
    // son `this` est BRUT -- ni global, ni enveloppe (`String.prototype.trim.call(null)`
    // lève, `Error.prototype.toString.call(1)` aussi).
  } else if (this_v.is_nullish()) {
    this_trame = Value::object(global_);
  } else if (!this_v.is_object()) {
    Box* b = envelopper(this_v);
    if (b == nullptr) return Empile::Tas;
    this_trame = Value::object(b);
  }
  Env* env = heap_.new_env(EnvKind::Declarative, nullptr, f->scope());
  if (env == nullptr) return Empile::Tas;
  Obj* liaisons = env->object();
  // LA REMONTÉE (ES5.1 §10.5), dans CET ORDRE : paramètres, puis fonctions,
  // puis var -- un `var` homonyme d'un paramètre ne l'écrase PAS. Liaisons
  // kWritable | kEnumerable, NON configurables (§5.4 : `delete` rend faux).
  const uint8_t drapeaux = kWritable | kEnumerable;
  for (size_t i = 0; i < g.parametres.size(); ++i) {
    const Value v = i < argc ? pile_[argv + i] : Value::undefined();
    if (Property* p = liaisons->find_own(g.parametres[i])) {   // doublon : le DERNIER gagne
      Heap::note_write(liaisons);   // un maillon NEUF : l'époque ne bouge pas
      p->value = v;
    }
    else if (!liaisons->add_own(heap_, g.parametres[i], v, drapeaux)) return Empile::Tas;
  }
  for (uint32_t gi : g.fonctions) {
    Fun* fn = creer_fonction(ch, gi, env, Value());
    if (fn == nullptr) return Empile::Tas;
    Str* nom = ch->gabarits[gi].nom;
    if (Property* p = liaisons->find_own(nom)) {   // l'emporte sur un paramètre
      Heap::note_write(liaisons);
      p->value = Value::function(fn);
    }
    else if (!liaisons->add_own(heap_, nom, Value::function(fn), drapeaux)) return Empile::Tas;
  }
  // `arguments` (ES5.1 §10.5 étapes 6-7), APRÈS les fonctions et AVANT les
  // var : un paramètre ou une fonction nommés `arguments` l'emportent, une
  // `var arguments` non. Construit SI ET SEULEMENT SI le corps le mentionne
  // OU contient un eval direct (D.2 m30 : l'occurrence peut vivre dans une
  // chaîne). Une FLÉCHÉE n'en a jamais : le sien se résout dans l'englobante,
  // que l'analyseur a marquée (ast_parser.cpp, marquer()).
  // Et pas d'objet si le corps déclare `let arguments` (ES2015 §9.2.12 étape
  // 18 ; le compilateur pose kFunLexicalArguments).
  if (!(g.flags & kFunArrow) && (g.flags & (kFunUsesArguments | kFunHasDirectEval)) &&
      !(g.flags & kFunLexicalArguments) && liaisons->find_own(atomes_[kArguments]) == nullptr) {
    Args* a = creer_arguments(f, env, argv, argc);
    if (a == nullptr || !liaisons->add_own(heap_, atomes_[kArguments], Value::object(a), drapeaux))
      return Empile::Tas;
  }
  for (Str* nom : g.vars)
    if (liaisons->find_own(nom) == nullptr && !liaisons->add_own(heap_, nom, Value(), drapeaux))
      return Empile::Tas;
  Frame nf;
  nf.chunk = ch;
  nf.pc = g.entree;
  nf.env = env;
  nf.this_v = this_trame;
  nf.callee = f;
  nf.retour = retour;
  nf.dest = dest;
  nf.base_pile = sp_;
  nf.base_gestionnaires = static_cast<uint32_t>(gestionnaires_.size());
  nf.env_variables = env;
  trames_.push_back(nf);
  return Empile::Ok;
}

// LE RETOUR (opcode Return) -- l'autre moitié du §9.4.
Step Vm::op_return() { return rendre(pile_[--sp_]); }

// RENDRE `v` à qui la trame courante la doit : Return d'une fonction, et End
// de la trame d'un eval (sa valeur de complétion).
Step Vm::rendre(Value v) {
  const Frame fini = trames_.back();
  trames_.pop_back();
  sp_ = fini.base_pile;
  // Ses gestionnaires partent avec elle : un `return` qui sort d'un try SANS
  // finally n'émet aucun TryEnd (compiler.cpp, retour()).
  gestionnaires_.resize(fini.base_gestionnaires);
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
      // INACCESSIBLE : `return` hors d'une fonction est une erreur PRÉCOCE, la
      // trame Fin sort par End. ⚠️ trames_ est VIDE ici -- jamais back().
      assert(false && "Return dans la trame du programme");
      resultat_ = v;
      return Step::Returned;
  }
  return Step::Returned;
}

Step Vm::tas_epuise() {
  cause_ = AbortCause::Heap;
  return Step::Aborted;
}

// COLLECTER ET REJOUER SUR REFUS (§9.2 ; revue finale de la phase A, N1).
// Le seuil réarmé est mesuré quand les temporaires de pile vivent encore : il
// peut s'asseoir près du plafond, et l'instruction suivante qui alloue gros
// atteint le plafond AVANT qu'un point de sûreté ne collecte -- alors que le
// tas est plein de déchets. Aucune politique de seuil seule ne l'évite (deux
// essayées par la revue, toutes deux avortent). D'où : un refus AVANT tout
// effet visible rembobine l'instruction ; le refus a posé la pression
// (Heap::refus_), le point de sûreté collecte, l'instruction se réexécute.
// UNE FOIS : après une collecte faite pour elle, un second refus est un vrai
// plafond. Et si rien ne ferait collecter le point de sûreté (un refus sans
// pression : une chaîne au-delà de kMaxLength, que new_string refuse sans
// toucher au tas), rejouer ne changerait rien : Abort(Heap) tout de suite.
Step Vm::refus_du_tas() {
  if (rejeu_ || !heap_.pressure()) return tas_epuise();
  rejeu_ = true;
  ++rejeux_;
  return Step::Retry;
}

Step Vm::echec_suppression(int s) {
  if (s == -2) return lever(ErrorKind::RangeError, u"trop de propriétés sur un objet");
  return refus_du_tas();
}

Step Vm::echec_empile(Empile e) {
  if (e == Empile::Profondeur) return lever(ErrorKind::RangeError, u"pile d'exécution épuisée");
  return refus_du_tas();
}

// L'erreur et sa ligne sont fabriquées AVANT que rien ne soit posé : un refus
// laisse exception_ intact, et l'objet à moitié fait est un déchet.
Step Vm::lever(ErrorKind k, std::u16string_view message) {
  const Value e = fabriquer_erreur(k, message);
  if (e.is_undefined()) return refus_du_tas();
  exception_ = e;
  return Step::Threw;
}

Step Vm::lever_apres_effet(ErrorKind k, std::u16string_view message) {
  const Value e = fabriquer_erreur(k, message);
  if (e.is_undefined()) return tas_epuise();
  exception_ = e;
  return Step::Threw;
}

// make_error, plus LA LIGNE DE L'INSTRUCTION QUI LÈVE (§19.1 : la rangée porte
// le message ET la ligne). `lineNumber`, le nom que Firefox donne à la même
// donnée. undefined au plafond.
Value Vm::fabriquer_erreur(ErrorKind k, std::u16string_view message) {
  const Value e = make_error(k, message);
  if (e.is_undefined()) return e;
  if (!trames_.empty()) {
    const uint32_t ligne = trames_.back().chunk->line_of(ip_);
    if (!e.as_obj()->add_own(heap_, atomes_[kLineNumber], Value::number(ligne), kWritable | kConfigurable))
      return Value();
  }
  return e;
}

// RATTRAPER (tâche 9). Le gestionnaire le plus récent est dépilé ; les
// trames AU-DESSUS de la sienne sont abandonnées -- une trame RetourVers::Recu
// dépilée ainsi n'écrit RIEN dans le `recu` de son appelant : l'instruction
// appelante est abandonnée avec elle. Puis, dans la trame qui rattrape :
//   - sp et le maillon reviennent à leur état du TryBegin (ce que
//     l'instruction abandonnée avait poussé -- arguments, base d'un appel par
//     `with`, valeur tenue d'une coercition -- disparaît avec sp) ;
//   - son instruction en cours est ABANDONNÉE : étape 0, `recu` vidé (sans
//     quoi la première instruction du catch ou de la copie de finally se
//     croirait au retour d'un appel interne) ;
//   - l'exception est poussée, et le pc va à la cible.
// Les gestionnaires des trames abandonnées sont déjà partis : chacun est plus
// récent que celui qu'on dépile, qui est le plus récent de tous.
bool Vm::rattraper() {
  if (gestionnaires_.empty()) return false;
  const Gestionnaire g = gestionnaires_.back();
  gestionnaires_.pop_back();
  assert(g.trame < trames_.size());
  trames_.resize(g.trame + 1);
  Frame& f = trames_.back();
  assert(f.base_gestionnaires <= gestionnaires_.size());
  sp_ = g.sp;
  f.env = g.env;
  f.etape = 0;
  f.recu = Value();
  f.pc = g.cible;
  pile_[sp_++] = exception_;
  exception_ = Value();
  return true;
}

// LIRE `nom` EN DONNÉES sur `o` et ses prototypes, sans appeler de JS :
// le texte d'une chaîne, ou un repli nommé.
namespace {
enum class Lu : uint8_t { Absent, Chaine, Accesseur, PasUneChaine };
Lu lire_en_donnees(const Obj* o, const Str* nom, std::u16string& out) {
  for (const Obj* x = o; x != nullptr; x = x->prototype()) {
    const Property* p = x->find_own(nom);
    if (p == nullptr) continue;
    if (p->flags & kAccessor) return Lu::Accesseur;
    if (p->value.is_undefined()) return Lu::Absent;
    if (!p->value.is_string()) return Lu::PasUneChaine;
    out = std::u16string(p->value.as_str()->view());
    return Lu::Chaine;
  }
  return Lu::Absent;
}
}  // namespace

// ES5.1 §15.11.4.4 (Error.prototype.toString), lu en DONNÉES : `name` absent
// ou illisible -> "Error" ; `message` absent -> "" ; l'un vide -> l'autre
// seul. Une primitive est décrite telle quelle (une chaîne SANS guillemets).
// ⚠️ Pas de `lineNumber` ici : la rangée le lira à part (phase C).
std::u16string Vm::describe_exception(const Value& exc) const {
  if (!exc.is_object()) {
    if (exc.is_string()) return std::u16string(exc.as_str()->view());
    return decrire(exc);
  }
  const Obj* o = exc.as_obj();
  std::u16string nom, message;
  if (lire_en_donnees(o, atomes_[kName], nom) != Lu::Chaine) nom = u"Error";
  switch (lire_en_donnees(o, atomes_[kMessage], message)) {
    case Lu::Chaine: break;
    case Lu::Absent: message.clear(); break;
    case Lu::Accesseur: message = u"(message illisible : accesseur non appelé)"; break;
    case Lu::PasUneChaine: message = u"(message illisible : pas une chaîne)"; break;
  }
  if (nom.empty()) return message;
  if (message.empty()) return nom;
  return nom + u": " + message;
}

// UN APPEL INTERNE (§9.4) : l'étape est posée AVANT de pousser (`f` pendrait
// après), l'appelé ne prend RIEN sur la pile de l'appelant (base_pile = sp_).
// ⚠️ Un échec SANS trame poussée (l'eval d'une source interrompue pendant
// sa compilation, une erreur) rend l'étape d'AVANT : l'instruction rejouée ne
// doit pas croire un appel en vol.
Step Vm::appel_interne(Value fn, Value this_v, uint32_t argv, uint32_t argc, uint32_t etape) {
  const uint32_t avant = trames_.back().etape;
  trames_.back().etape = etape;
  const Step st = appeler(static_cast<Fun*>(fn.as_obj()), this_v, argv, argc, RetourVers::Recu, 0);
  if (st != Step::Pushed && st != Step::Returned) trames_.back().etape = avant;
  return st;
}

// TOUT APPEL D'UN Fun (§9.4, §12.1), `new` compris. UNE BOUCLE BORNÉE, jamais
// une récursion : `call` relit les MÊMES cases (le receveur devient le 1er
// argument), `bind` et `apply` posent leurs arguments AU-DESSUS de tout ce qui
// est déjà écrit (`haut`) -- sans rien toucher au-dessous : un Retry rejoue
// l'instruction intacte (§9.2), et l'opérande `argc` de Call, figé dans le
// bytecode, désigne toujours les mêmes cases.
// `en_place` : le receveur (case this_slot) et les arguments sont des cases de
// l'instruction -- les conversions d'un natif s'y font EN PLACE. Faux pour un
// appel interne (Recu) et dès qu'un `bind` ou un `apply` a recopié : une
// conversion qui exige du JS passe alors par le TREMPLIN.
// ⚠️ ÉCART AU BRIEF : `haut` et non `sp_`. Les éléments d'un `apply` déplié par
// un autre (`apply.apply(g, [o, [p]])`) étaient écrits à sp_, SUR le receveur
// `o` que le premier y avait posé -- `g` recevait `p` pour `this`.
Step Vm::appeler(Fun* f, Value this_v, uint32_t argv, uint32_t argc, RetourVers retour, uint32_t dest) {
  const bool construit = retour == RetourVers::Construit;
  uint32_t this_slot = retour == RetourVers::Pile ? argv - 1 : kHorsPile;   // Call : [fn][this][args]
  bool en_place = retour != RetourVers::Recu;                               // Pile, Construit : l'instruction
  uint32_t haut = std::max(sp_, argv + argc);
  for (uint32_t tours = 0;; ++tours) {
    if (tours > kMaxDepliage) return lever(ErrorKind::RangeError, u"pile d'exécution épuisée (dépliage d'appels)");
    // SWITCH EXHAUSTIF : une forme de Fun neuve (phase C) ne compile pas sans
    // qu'on décide comment elle s'appelle.
    switch (f->form()) {
      case FunForm::Script: {
        if (construit) return construire_script(f, argv, argc, dest);
        const Empile e = push_frame(f, this_slot == kHorsPile ? this_v : pile_[this_slot], argv, argc, retour, dest);
        if (e != Empile::Ok) return echec_empile(e);
        return retour == RetourVers::Recu ? Step::Pushed : Step::Next;
      }
      case FunForm::Native: {
        // ⚠️ LE RECEVEUR : après un `call` ou un `apply`, this_slot désigne la case
        // du nouveau receveur et `this_v` est encore l'ANCIENNE valeur (la cible de
        // `apply`) -- c'est la valeur de la case qu'on passe, partout.
        const Value recv = construit ? Value() : this_slot == kHorsPile ? this_v : pile_[this_slot];
        // ⚠️ `f.call()` / `f.apply()` SANS ARGUMENT : le receveur (undefined) n'est
        // plus une case -- le convertir en place est impossible (l'assert
        // d'appeler_natif). Hors place, alors : sa conversion est sans JS.
        const bool sur_place = en_place && (construit || this_slot != kHorsPile);
        if (!sur_place && exige_js_pour(f, construit, recv, argv, argc))
          return pousser_tremplin(f, recv, argv, argc, retour, dest);
        return appeler_natif(f, recv, sur_place ? this_slot : kHorsPile, argv, argc, sur_place, retour, dest);
      }
      case FunForm::Bound: {
        // ES5.1 §15.3.4.5.1-.2 : [B…][a…] AU-DESSUS de `haut` -- les a… sont
        // tous au-dessous (cases de l'instruction, de l'appelant, ou d'un
        // dépliage précédent) : aucun chevauchement. [[Construct]] ignore le
        // `this` lié.
        const std::vector<Value>& b = f->bound_args();
        const uint32_t k = static_cast<uint32_t>(b.size());
        if (static_cast<size_t>(haut) + k + argc + 64 >= kMaxStack) return echec_empile(Empile::Profondeur);
        for (uint32_t i = 0; i < k; ++i) pile_[haut + i] = b[i];
        for (uint32_t i = 0; i < argc; ++i) pile_[haut + k + i] = pile_[argv + i];
        this_v = f->bound_this();
        this_slot = kHorsPile;
        argv = haut;
        argc += k;
        haut = argv + argc;
        en_place = false;
        f = f->bound_target();   // jamais une Bound (aplatie)
        continue;
      }
      case FunForm::Intrinsic:
        ++intrinseques_[static_cast<size_t>(f->intrinsic())];
        switch (f->intrinsic()) {
          // Appelé AUTREMENT que par `eval(…)` nu : un eval INDIRECT (§12.1).
          case IntrinsicId::Eval:
            if (construit) return lever(ErrorKind::TypeError, u"`eval` n'est pas un constructeur");
            return entrer_eval(argv, argc, false, retour, dest);
          // [[Call]] et [[Construct]] identiques (ES5.1 §15.3.1.1).
          case IntrinsicId::Function:
            if (!en_place && exige_js_pour(f, true, Value(), argv, argc))
              return pousser_tremplin(f, Value(), argv, argc, retour, dest);
            return construire_fonction(argv, argc, en_place, retour, dest);
          case IntrinsicId::Call: {
            if (construit) return lever(ErrorKind::TypeError, u"Function.prototype.call n'est pas un constructeur");
            const Value cible = this_slot == kHorsPile ? this_v : pile_[this_slot];
            if (!est_fonction(cible)) return lever(ErrorKind::TypeError, u"Function.prototype.call : le receveur n'est pas une fonction");
            f = static_cast<Fun*>(cible.as_obj());
            // Le 1er argument devient le receveur : LA MÊME case -- rien ne bouge.
            if (argc > 0) {
              this_slot = argv;
              ++argv;
              --argc;
            } else {
              this_slot = kHorsPile;
              this_v = Value();
            }
            continue;
          }
          case IntrinsicId::Apply: {
            if (construit) return lever(ErrorKind::TypeError, u"Function.prototype.apply n'est pas un constructeur");
            const Value cible = this_slot == kHorsPile ? this_v : pile_[this_slot];
            if (!est_fonction(cible)) return lever(ErrorKind::TypeError, u"Function.prototype.apply : le receveur n'est pas une fonction");
            // LE RETOUR DE L'AIDE DE L'AMORCE (ci-dessous) : l'instruction se réexécute et
            // repasse ICI, par le même chemin ; la case du second argument reçoit le
            // tableau dense -- EN PLACE, une conversion faite (l'état sûr (a) du §9.2) --,
            // et l'étape revient à 0 : la lecture en données qui suit ne peut plus échouer
            // sur un accesseur.
            if (en_place && argc > 1 && trames_.back().etape == kEtapeApply) {
              Frame& t = trames_.back();
              pile_[argv + 1] = t.recu;
              t.recu = Value();
              t.etape = 0;
            }
            const Value tab = argc > 1 ? pile_[argv + 1] : Value();
            Fun* apply = f;
            f = static_cast<Fun*>(cible.as_obj());
            if (argc > 0) {
              this_slot = argv;
            } else {
              this_slot = kHorsPile;
              this_v = Value();
            }
            if (tab.is_nullish()) {
              argc = 0;
              continue;
            }
            if (!tab.is_object()) return lever(ErrorKind::TypeError, u"Function.prototype.apply : le second argument n'est pas un objet");
            // LE CHEMIN EN DONNÉES : length et indices lus SANS JS (un Arr, un
            // `arguments`, un objet dont `length` et les indices sont des données
            // primitives). Les éléments AU-DESSUS de `haut`.
            uint32_t n = 0;
            const Lecture l = lire_tableau_en_donnees(tab.as_obj(), haut, kMaxArgumentsApply, n);
            if (l == Lecture::TropLong) return lever(ErrorKind::RangeError, u"Function.prototype.apply : trop d'arguments");
            if (l == Lecture::ExigeJs) {
              // UN ACCESSEUR (ou un `length` objet) : CreateListFromArrayLike en JavaScript,
              // l'aide de l'amorce %ArrayLikeToDense (§12.1, ligne `apply`). `tab` est une
              // case de l'instruction : un appel interne, rendu à l'étape kEtapeApply. Sinon
              // (un dépliage a recopié les opérandes) : le TREMPLIN rejoue cet `apply`
              // lui-même, dans une trame à soi où ses opérandes SONT en place.
              if (aide_tableau_ == nullptr)
                return lever(ErrorKind::TypeError, u"Function.prototype.apply sur un objet à accesseurs : l'aide de l'amorce est absente");
              if (en_place) return appel_interne(Value::function(aide_tableau_), Value(), argv + 1, 1, kEtapeApply);
              return pousser_tremplin(apply, cible, argv, 2, retour, dest);
            }
            if (l == Lecture::Tas) return refus_du_tas();
            argv = haut;
            argc = n;
            haut = argv + argc;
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

// [[Construct]] D'UNE FONCTION DE SCRIPT (ES5.1 §13.2.2) : une fléchée n'en a
// pas ; l'objet neuf hérite de F.prototype -- NON configurable sur toute
// fonction, jamais un accesseur (§9.4) --, ou d'Object.prototype s'il n'est
// pas un objet. L'objet est la PREMIÈRE allocation : un refus se rejoue.
Step Vm::construire_script(Fun* f, uint32_t argv, uint32_t argc, uint32_t dest) {
  const uint8_t drapeaux = f->chunk()->gabarits[f->gabarit()].flags;
  if (drapeaux & kFunArrow) return lever(ErrorKind::TypeError, u"une fonction fléchée n'est pas un constructeur");
  // UNE INTÉGRÉE DE L'AMORCE n'a pas de [[Construct]] (ES5.1 §15 : « sauf
  // mention contraire »), sauf un constructeur posé par %InstallCtor. Ici et non
  // dans op_appel : un `new` déplié (une Bound vers une intégrée) passe aussi ici.
  if ((drapeaux & kFunBuiltin) && !f->is_bootstrap_constructor())
    return lever(ErrorKind::TypeError, u"une fonction intégrée n'est pas un constructeur");
  const Trouve t = trouver(f, atomes_[kPrototype], false);
  Obj* proto = (t.present && (t.prop == nullptr || !(t.prop->flags & kAccessor)) && t.valeur.is_object())
                   ? t.valeur.as_obj()
                   : intr_.object_proto;
  PlainObj* o = heap_.new_object(proto);
  if (o == nullptr) return refus_du_tas();
  const Empile e = push_frame(f, Value::object(o), argv, argc, RetourVers::Construit, dest);
  if (e != Empile::Ok) return echec_empile(e);
  return Step::Next;
}

bool Vm::exige_js_pour(const Fun* f, bool construit, const Value& recv, uint32_t argv, uint32_t argc) const {
  auto exige = [](const Value& v, Coerce c) { return v.is_object() && (c == Coerce::ToString || c == Coerce::ToNumber); };
  if (f->form() == FunForm::Intrinsic && f->intrinsic() == IntrinsicId::Function) {
    for (uint32_t i = 0; i < argc; ++i)
      if (pile_[argv + i].is_object()) return true;   // chaque argument en ToString
    return false;
  }
  if (f->form() != FunForm::Native) return false;
  const NativeEntry& e = kNatives[f->native_index()];
  if (!construit && exige(recv, e.receveur)) return true;
  for (uint32_t i = 0; i < argc; ++i)
    if (exige(pile_[argv + i], i < e.arguments.size() ? e.arguments[i] : e.reste)) return true;
  return false;
}

// LE TREMPLIN. La profondeur d'abord -- puis plus rien n'échoue : [this, a0…] à
// partir de sp_ (comme memmove : les a… peuvent être déjà au-dessus de sp_),
// la trame (base_pile = l'ancien sp_), et sp_ au-dessus de ses opérandes.
// Op::Tremplin les trouve alors EN PLACE, dans sa propre trame.
Step Vm::pousser_tremplin(Fun* f, Value this_v, uint32_t argv, uint32_t argc, RetourVers retour,
                          uint32_t dest) {
  if (trames_.size() >= kMaxStack / 2 || static_cast<size_t>(sp_) + 1 + argc + 64 >= kMaxStack)
    return echec_empile(Empile::Profondeur);
  const uint32_t base = sp_;
  if (argv < base + 1) {
    for (uint32_t i = argc; i-- > 0;) pile_[base + 1 + i] = pile_[argv + i];   // vers le haut : à rebours
  } else {
    for (uint32_t i = 0; i < argc; ++i) pile_[base + 1 + i] = pile_[argv + i];
  }
  pile_[base] = this_v;
  Frame nf;
  nf.chunk = tremplin_;
  nf.pc = 0;
  nf.env = env_global_;
  nf.env_variables = env_global_;
  nf.this_v = this_v;
  nf.callee = f;
  nf.retour = retour;
  nf.dest = dest;
  nf.base_pile = base;
  nf.base_gestionnaires = static_cast<uint32_t>(gestionnaires_.size());
  trames_.push_back(nf);
  sp_ = base + 1 + argc;
  return retour == RetourVers::Recu ? Step::Pushed : Step::Next;
}

namespace {
// Le texte d'une PRIMITIVE (ToString, ES5.1 §9.8), sans allouer au tas.
std::u16string texte_primitif(const Value& v) {
  switch (v.js_type()) {
    case Type::Undefined: return u"undefined";
    case Type::Null: return u"null";
    case Type::Bool: return v.as_bool() ? u"true" : u"false";
    case Type::Number: return nombre_en_texte(v.as_number());
    case Type::String: return std::u16string(v.as_str()->view());
    case Type::Object:
    case Type::Function: break;
  }
  assert(false && "texte_primitif sur un objet : ToPrimitive n'est pas passé");
  return u"";
}
}  // namespace

// `Function(p1, …, pn, corps)` (ES5.1 §15.3.2.1). Les conversions d'abord, dans
// l'ordre (étapes 3-5 : chaque p, puis le corps), EN PLACE et reprenables ; puis
// la compilation -- interrompue, l'instruction se REJOUE (la compilation n'a
// aucun effet, ses conversions faites sont sautées) ; une erreur est une
// SyntaxError RATTRAPABLE --, puis la fermeture sur la portée GLOBALE (étape
// 11 : le maillon lexical du programme, jamais celui de l'appelant ; §20.3).
Step Vm::construire_fonction(uint32_t argv, uint32_t argc, bool en_place, RetourVers retour, uint32_t dest) {
  if (en_place) {
    for (uint32_t i = 0; i < argc; ++i) {
      const Step st = convertir_operande(1 + i, argv + i, Coerce::ToString, false);
      if (st != Step::Next) return st;
    }
  }
  std::u16string params, corps;
  for (uint32_t i = 0; i < argc; ++i) {
    const Value& v = pile_[argv + i];
    assert(!v.is_object() && "appeler() prend le tremplin pour un argument objet hors place");
    if (i + 1 == argc) {
      corps = texte_primitif(v);
    } else {
      if (i > 0) params += u',';
      params += texte_primitif(v);
    }
  }
  CompileError err;
  Chunk* c = Compiler::compile_function(heap_, params, corps, *interruption_, err);
  if (c == nullptr) {
    if (err.interrupted) return Step::Interrupted;
    if (err.heap) return refus_du_tas();
    return lever(ErrorKind::SyntaxError, err.message);
  }
  // ⚠️ `c` n'est tenu par RIEN jusqu'à la fermeture posée sur la pile : aucune
  // collecte ne tombe dans une instruction (§9.2).
  Fun* fn = creer_fonction(c, 1, env_lexical_, Value());
  if (fn == nullptr) return refus_du_tas();
  if (retour == RetourVers::Recu) {
    // UN APPEL INTERNE RENDU SANS TRAME (comme un natif).
    trames_.back().recu = Value::function(fn);
    trames_.back().pc = ip_;
    return Step::Returned;
  }
  pile_[dest] = Value::function(fn);
  sp_ = dest + 1;
  return Step::Next;
}

// LE CHEMIN EN DONNÉES D'`apply`. Une propriété lue sans JS : une donnée (propre
// ou héritée, liaison d'un `arguments` comprise -- trouver()), une case dense,
// l'unité d'une Box String ; un accesseur -> ExigeJs.
Vm::Lecture Vm::lire_tableau_en_donnees(Obj* o, uint32_t vers, uint32_t max, uint32_t& n) {
  n = 0;
  uint32_t longueur = 0;
  if (o->cell_kind() == CellKind::Arr) {
    longueur = static_cast<Arr*>(o)->length();
  } else {
    const Trouve t = trouver(o, atomes_[kLength], true);
    if (t.present) {
      if (t.prop != nullptr && (t.prop->flags & kAccessor)) return Lecture::ExigeJs;
      if (t.valeur.is_object()) return Lecture::ExigeJs;   // ToNumber -> ToPrimitive : du JS
      longueur = to_uint32(primitive_en_nombre(t.valeur));   // ES5.1 §15.3.4.3 étape 6
    }
  }
  // ⚠️ La place sur la pile aussi : au-delà, la même RangeError nommée.
  if (longueur > max || static_cast<size_t>(vers) + longueur + 64 >= kMaxStack) return Lecture::TropLong;
  const Arr* dense = o->cell_kind() == CellKind::Arr ? static_cast<Arr*>(o) : nullptr;
  for (uint32_t i = 0; i < longueur; ++i) {
    if (dense != nullptr && i < dense->dense().size()) {
      pile_[vers + i] = dense->dense()[i];
      continue;
    }
    // Les clés CALCULÉES ne sont jamais internées (§7.1).
    Str* cle = heap_.new_string(large(std::to_string(i)));
    if (cle == nullptr) return Lecture::Tas;
    const Trouve t = trouver(o, cle, true);
    Value v;
    if (t.present) {
      if (t.prop != nullptr && (t.prop->flags & kAccessor)) return Lecture::ExigeJs;
      v = t.valeur;
      if (t.prop == nullptr) {
        // L'INDICE D'UNE Box String : présent sans valeur (trouver), l'unité se fabrique ici.
        if (const Str* s = chaine_de_box(t.porteur); s != nullptr && i < s->length()) {
          const char16_t u = s->unit_at(i);
          Str* r = heap_.new_string(std::u16string_view(&u, 1));
          if (r == nullptr) return Lecture::Tas;
          v = Value::string(r);
        }
      }
    }
    pile_[vers + i] = v;
  }
  n = longueur;
  return Lecture::Ok;
}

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
    return lever(ErrorKind::TypeError, nom_complet(e) + u" n'est pas un constructeur");
  const Value self = this_slot == kHorsPile ? this_v : pile_[this_slot];
  if (!construit && e.receveur_verifie != Verif::Aucune && !verifie(self, e.receveur_verifie))
    return lever(ErrorKind::TypeError, nom_complet(e) + u" exige " + nom_de_verif(e.receveur_verifie));
  auto spec = [&e](uint32_t i) { return i < e.arguments.size() ? e.arguments[i] : e.reste; };
  // HORS PLACE : un APPEL INTERNE (accesseur, valueOf/toString), ou un appel
  // DÉPLIÉ (bind, apply) dont les opérandes ne sont plus des cases de
  // l'instruction. Le receveur est une valeur ; les arguments sont des cases de
  // l'APPELANT -- la valeur d'un `o.x = v` que SetProp laisse comme résultat :
  // les convertir sous lui changerait `(o.x = 5) + ''` en silence -- ou d'un
  // dépliage, au-dessus de sp_. Ils sont RECOPIÉS au-dessus de TOUT (aucune
  // collecte dans une instruction : ces cases n'ont pas à être tracées), SANS
  // toucher sp_ ni l'étape de l'appelant, et seules les conversions SANS
  // JavaScript y ont lieu (convertir_sans_js) : appeler() a pris le TREMPLIN
  // s'il en fallait (exige_js_pour).
  // ⚠️ PAS `this_slot == kHorsPile` : `CallIntrinsic` (12a) a un receveur hors pile
  // et des arguments EN PLACE -- `%ToString(objet)` doit y tourner du JS, par trame.
  if (!operandes_en_place) {
    assert(!exige_js_pour(f, construit, self, argv, argc) && "appeler() aurait dû prendre le tremplin");
    const uint32_t base = std::max(sp_, argv + argc);   // au-dessus des sources : aucun chevauchement
    if (static_cast<size_t>(base) + 1 + argc + 64 >= kMaxStack) return echec_empile(Empile::Profondeur);
    for (uint32_t i = 0; i < argc; ++i) pile_[base + 1 + i] = pile_[argv + i];
    pile_[base] = self;
    this_slot = base;
    argv = base + 1;
    if (!construit && e.receveur != Coerce::None) {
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
#ifndef NDEBUG
  const uint64_t epoque_natif = Heap::write_epoch();
#endif
  const Completion c = (construit ? e.construire : e.fn)(*this, recv, &pile_[argv], argc, *interruption_);
  switch (c.kind) {
    case Completion::Kind::Normal:
#ifndef NDEBUG
      // LE CROCHET DE L'ASSERT D'ÉPOQUE (force_retry_after_a_native_write_for_tests) :
      // un natif qui a ÉCRIT voit son succès changé en Retry -- dispatch() doit tomber.
      if (rejeu_force_ && Heap::write_epoch() != epoque_natif) {
        rejeu_force_ = false;
        return Step::Retry;
      }
#endif
      if (retour == RetourVers::Recu) {
        // UN APPEL INTERNE RENDU SANS TRAME (le précédent : entrer_eval) :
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
      // AVANT tout effet visible (Global Constraints) : l'instruction sera
      // rejouée en entier, et un effet déjà fait le serait deux fois.
      assert(Heap::write_epoch() == epoque_natif && "un natif interrompu après une écriture sur un objet préexistant");
      return Step::Interrupted;
    case Completion::Kind::Abort:
      return e.rejouable ? refus_du_tas() : tas_epuise();
  }
  return tas_epuise();
}

// LA CONVERSION EN PLACE DE L'OPÉRANDE `k` d'un natif (§9.4), dans la case
// `slot`. Ses étapes sont [5k, 5k+4] : to_primitive lit son étape LOCALE par
// `etape % 5` et sa base par `etape - locale` -- c'est pourquoi chaque
// opérande occupe exactement cinq étapes. `etape >= 5(k+1)` : déjà converti
// lors d'une exécution précédente de la MÊME instruction -- sauté.
Step Vm::convertir_operande(uint32_t k, uint32_t slot, Coerce c, bool receveur) {
  {
    Frame& f = trames_.back();
    f.etape = std::max(f.etape, kEtapesConversion * k);
    if (f.etape >= kEtapesConversion * (k + 1)) return Step::Next;
  }
  const Value v = pile_[slot];
  switch (c) {
    case Coerce::None: break;
    case Coerce::ToString:
    case Coerce::ToNumber: {
      if (receveur && c == Coerce::ToString && v.is_nullish())   // CheckObjectCoercible
        return lever(ErrorKind::TypeError, u"le receveur ne peut pas être " + decrire(v));
      if (!receveur && v.is_undefined()) break;   // laissé au natif (native.hpp, Coerce)
      if (v.is_object()) {
        // Du JavaScript peut tourner : Pushed (la réexécution reprendra à
        // l'étape que to_primitive a notée), Threw, Retry -- rendus tels quels.
        const Step st = to_primitive(slot, c == Coerce::ToString);
        if (st != Step::Next) return st;
      }
      const Value p = pile_[slot];
      if (c == Coerce::ToString) {
        Str* str = en_chaine(p);
        if (str == nullptr) return refus_du_tas();
        pile_[slot] = Value::string(str);
      } else {
        pile_[slot] = Value::number(primitive_en_nombre(p));
      }
      break;
    }
    case Coerce::ToObject: {
      if (v.is_nullish()) return lever(ErrorKind::TypeError, decrire(v) + u" ne peut pas être converti en objet");
      if (v.is_object()) break;
      Box* b = envelopper(v);
      if (b == nullptr) return refus_du_tas();
      pile_[slot] = Value::object(b);
      break;
    }
  }
  trames_.back().etape = kEtapesConversion * (k + 1);
  return Step::Next;
}

// LA MÊME TABLE, SANS JAVASCRIPT ET SANS ÉTAPE : un appel HORS PLACE (Recu,
// dépliage) n'a pas d'étape à lui. PRÉCONDITION : pas un objet sous ToString ni
// ToNumber (appeler_natif l'a refusé avant).
Step Vm::convertir_sans_js(Value& v, Coerce c, bool receveur) {
  assert(!(v.is_object() && (c == Coerce::ToString || c == Coerce::ToNumber)));
  switch (c) {
    case Coerce::None: break;
    case Coerce::ToString:
      if (receveur && v.is_nullish())   // CheckObjectCoercible
        return lever(ErrorKind::TypeError, u"le receveur ne peut pas être " + decrire(v));
      if (!receveur && v.is_undefined()) break;
      if (Str* str = en_chaine(v)) v = Value::string(str);
      else return refus_du_tas();
      break;
    case Coerce::ToNumber:
      if (!receveur && v.is_undefined()) break;
      v = Value::number(primitive_en_nombre(v));
      break;
    case Coerce::ToObject: {
      if (v.is_nullish()) return lever(ErrorKind::TypeError, decrire(v) + u" ne peut pas être converti en objet");
      if (v.is_object()) break;
      Box* b = envelopper(v);
      if (b == nullptr) return refus_du_tas();
      v = Value::object(b);
      break;
    }
  }
  return Step::Next;
}

// L'EVAL, DIRECT OU INDIRECT (ES5.1 §15.1.2.1, §10.4.2). Une non-chaîne est
// rendue telle quelle ; une chaîne est COMPILÉE ICI, au milieu de
// l'instruction -- une compilation interrompue rend Interrupted et
// l'instruction est REJOUÉE en entier (la compilation n'a aucun effet
// observable : seulement des déchets pour la collecte suivante). Puis la
// trame : son maillon est NEUF (les let/const de l'eval n'en sortent pas),
// au-dessus de celui de l'appelant (direct) ou du maillon lexical du
// programme (indirect) ; ses `var` et fonctions vont dans le maillon VARIABLE
// de l'appelant (direct) ou le global (indirect), CONFIGURABLES.
Step Vm::entrer_eval(uint32_t argv, uint32_t argc, bool direct, RetourVers retour, uint32_t dest) {
  const Value x = argc > 0 ? pile_[argv] : Value();
  if (!x.is_string()) {
    if (retour == RetourVers::Recu) {
      // Un appel INTERNE rendu sans trame : comme un retour Recu, l'appelant
      // RÉEXÉCUTE son instruction (pc rembobiné ici, étape intacte) et lit `recu`.
      trames_.back().recu = x;
      trames_.back().pc = ip_;
      return Step::Returned;
    }
    assert(retour == RetourVers::Pile);   // `new eval` est refusé par op_appel
    pile_[dest] = x;
    sp_ = dest + 1;
    return Step::Next;
  }
  if (trames_.size() >= kMaxStack / 2 || sp_ + 64 >= kMaxStack) return echec_empile(Empile::Profondeur);
  CompileError err;
  Chunk* c = Compiler::compile(heap_, x.as_str()->view(), CompileMode::Eval, *interruption_, err);
  if (c == nullptr) {
    if (err.interrupted) return Step::Interrupted;
    if (err.heap) return refus_du_tas();
    return lever(ErrorKind::SyntaxError, err.message);   // RATTRAPABLE (tâche 9)
  }
  // ⚠️ `c` n'est tenu par RIEN jusqu'à la trame poussée ci-dessous : aucune
  // collecte ne tombe dans une instruction (§9.2), c'est ce qui le rend sûr.
  const Frame& appelant = trames_.back();
  Env* variables = direct ? appelant.env_variables : env_global_;
  Env* parent = direct ? appelant.env : env_lexical_;
  const Value this_v = direct ? appelant.this_v : Value::object(global_);
  if (variables == env_global_) {
    const Step st = verifier_couche_lexicale(c, false);
    if (st != Step::Next) return st;
  }
  Env* env = heap_.new_env(EnvKind::Declarative, nullptr, parent);
  if (env == nullptr) return refus_du_tas();
  {
    const Step st = remonter(c, variables, env, true);
    if (st != Step::Next) return st;
  }
  Frame nf;
  nf.chunk = c;
  nf.pc = c->gabarits[0].entree;
  nf.env = env;
  nf.env_variables = variables;
  nf.this_v = this_v;
  nf.callee = nullptr;
  nf.retour = retour;
  nf.dest = dest;
  nf.base_pile = sp_;
  nf.base_gestionnaires = static_cast<uint32_t>(gestionnaires_.size());
  trames_.push_back(nf);   // `appelant` pend désormais
  return retour == RetourVers::Recu ? Step::Pushed : Step::Next;
}

// L'OBJET `arguments` d'un appel (ES5.1 §10.6) : les indices 0…argc-1 en
// propriétés propres, `length` et `callee` (inscriptibles, configurables, non
// énumérables), et la TABLE DES LIAISONS -- l'indice i < min(argc, nombre de
// paramètres) est lié au paramètre i, sauf si un paramètre de MÊME NOM plus à
// droite l'est déjà (étape 11 : on parcourt de droite à gauche, le dernier
// homonyme gagne).
Args* Vm::creer_arguments(Fun* f, Env* env, uint32_t argv, uint32_t argc) {
  const FunctionTemplate& g = f->chunk()->gabarits[f->gabarit()];
  const size_t n = std::min<size_t>(argc, g.parametres.size());
  std::vector<Str*> lies(n, nullptr);
  for (size_t i = n; i-- > 0;) {
    bool deja = false;
    for (size_t j = i + 1; j < n && !deja; ++j) deja = lies[j] == g.parametres[i];
    if (!deja) lies[i] = g.parametres[i];
  }
  Args* a = heap_.new_arguments(intr_.object_proto, env, lies);
  if (a == nullptr) return nullptr;
  for (uint32_t i = 0; i < argc; ++i) {
    Str* cle = heap_.new_string(large(std::to_string(i)));
    if (cle == nullptr || !a->add_own(heap_, cle, pile_[argv + i], kDefaultData)) return nullptr;
  }
  if (!a->add_own(heap_, atomes_[kLength], Value::number(argc), kWritable | kConfigurable) ||
      !a->add_own(heap_, atomes_[kCallee], Value::function(f), kWritable | kConfigurable))
    return nullptr;
  return a;
}

// La liaison qu'un indice LIÉ d'un `arguments` désigne : la propriété du
// paramètre dans le maillon de la fonction. nullptr si `o` n'est pas un
// `arguments`, si la clé n'est pas un indice lié, ou s'il a été délié.
Property* Vm::liaison_liee(Obj* o, const Str* cle) {
  if (o->cell_kind() != CellKind::Args) return nullptr;
  const Args* a = static_cast<const Args*>(o);
  uint32_t i = 0;
  if (!indice_de_tableau(cle, i) || i >= a->mapped().size() || a->mapped()[i] == nullptr) return nullptr;
  return a->env()->object()->find_own(a->mapped()[i]);
}

// ToObject D'UNE PRIMITIVE (ES5.1 §9.9) : une Box de la classe de la valeur,
// de prototype String/Number/Boolean.prototype.
Box* Vm::envelopper(const Value& v) {
  switch (v.js_type()) {
    case Type::String: return heap_.new_box(intr_.string_proto, v, BoxClass::String);
    case Type::Number: return heap_.new_box(intr_.number_proto, v, BoxClass::Number);
    case Type::Bool: return heap_.new_box(intr_.boolean_proto, v, BoxClass::Boolean);
    case Type::Undefined:
    case Type::Null:
    case Type::Object:
    case Type::Function: break;
  }
  assert(false && "envelopper hors d'une primitive non nulle");
  return nullptr;
}

// UNE FERMETURE. Une expression de fonction NOMMÉE lie son nom dans un
// maillon à elle, entre sa portée et son corps (ES5.1 §13) ; une fonction
// non fléchée reçoit son `prototype` (dont `constructor` la désigne).
Fun* Vm::creer_fonction(Chunk* c, uint32_t g, Env* portee, Value this_v) {
  const FunctionTemplate& t = c->gabarits[g];
  const bool fleche = (t.flags & kFunArrow) != 0;
  // Une intégrée de l'amorce n'a pas de `prototype` (ES5.1 §15 : « sauf mention
  // contraire ») : %InstallCtor pose celui d'un constructeur.
  const bool sans_prototype = fleche || (t.flags & kFunBuiltin) != 0;
  Env* scope = portee;
  if ((t.flags & kFunExpression) && t.nom != nullptr && !fleche) {
    scope = heap_.new_env(EnvKind::Declarative, nullptr, portee);
    if (scope == nullptr) return nullptr;
  }
  Fun* f = heap_.new_function(intr_.function_proto, c, g, scope, fleche ? this_v : Value());
  if (f == nullptr) return nullptr;
  // `length` = le nombre de paramètres, ni inscriptible, ni énumérable, ni
  // configurable (ES5.1 §13.2 étape 15, §12.9 de la spec) -- posée AVANT
  // `prototype` : l'ordre des navigateurs, ["length", …, "prototype"].
  if (!f->add_own(heap_, atomes_[kLength], Value::number(static_cast<double>(t.parametres.size())), 0))
    return nullptr;
  if (scope != portee && !scope->object()->add_own(heap_, t.nom, Value::function(f), 0)) return nullptr;
  if (!sans_prototype) {
    PlainObj* proto = heap_.new_object(intr_.object_proto);
    if (proto == nullptr ||
        !proto->add_own(heap_, atomes_[kConstructor], Value::function(f), kWritable | kConfigurable) ||
        !f->add_own(heap_, atomes_[kPrototype], Value::object(proto), kWritable))
      return nullptr;
  }
  return f;
}

// --- propriétés ----------------------------------------------------------------

// [[GetProperty]] sans appeler de JavaScript. `chaine` : avec les prototypes.
Vm::Trouve Vm::trouver(Obj* o, const Str* cle, bool chaine) {
  for (Obj* x = o; x != nullptr; x = chaine ? x->prototype() : nullptr) {
    if (x->cell_kind() == CellKind::Arr) {
      Arr* a = static_cast<Arr*>(x);
      if (same_text(cle, atomes_[kLength])) return Trouve{true, Value::number(a->length()), nullptr, x};
      uint32_t i = 0;
      if (indice_de_tableau(cle, i) && i < a->dense().size()) return Trouve{true, a->dense()[i], nullptr, x};
    }
    if (const Str* s = chaine_de_box(x)) {
      if (same_text(cle, atomes_[kLength])) return Trouve{true, Value::number(s->length()), nullptr, x};
      uint32_t i = 0;
      if (indice_de_tableau(cle, i) && i < s->length()) return Trouve{true, Value(), nullptr, x};   // voir lire()
    }
    if (Property* p = x->find_own(cle)) {
      // `arguments` LIÉ : la liaison du paramètre fait foi, la valeur de la
      // propriété est périmée (object.hpp, Args).
      if (const Property* l = liaison_liee(x, cle)) return Trouve{true, l->value, p, x};
      return Trouve{true, p->value, p, x};
    }
  }
  return Trouve{};
}

// [[Get]] : rend Next et `out`, ou Pushed si un accesseur est en vol (il
// rendra dans `recu` ; l'appelant le lira à l'étape `etape_appel`).
// ⚠️ SUR UNE PRIMITIVE, AUCUNE ENVELOPPE (§6.2) : une chaîne répond à `length`
// et à ses indices en direct, le reste se cherche sur String/Number/
// Boolean.prototype avec `this` = la primitive.
Step Vm::lire(const Value& base, Str* cle, uint32_t etape_appel, Value& out) {
  Obj* o = nullptr;
  if (base.is_nullish()) {
    return lever(ErrorKind::TypeError, u"impossible de lire " + std::u16string(cle->view()) + u" de " +
                                           decrire(base));
  }
  if (base.is_string()) {
    const Str* s = base.as_str();
    if (same_text(cle, atomes_[kLength])) {
      out = Value::number(static_cast<double>(s->length()));
      return Step::Next;
    }
    uint32_t i = 0;
    if (indice_de_tableau(cle, i) && i < s->length()) {
      const char16_t u = s->unit_at(i);
      Str* r = heap_.new_string(std::u16string_view(&u, 1));
      if (r == nullptr) return refus_du_tas();
      out = Value::string(r);
      return Step::Next;
    }
    o = intr_.string_proto;
  } else if (!base.is_object()) {
    o = prototype_primitif(intr_, base);
  } else {
    o = base.as_obj();
  }
  const Trouve t = trouver(o, cle, true);
  if (!t.present) {
    out = Value();
    return Step::Next;
  }
  if (t.prop != nullptr && (t.prop->flags & kAccessor)) {
    if (est_fonction(t.prop->getter)) return appel_interne(t.prop->getter, base, sp_, 0, etape_appel);
    out = Value();
    return Step::Next;
  }
  if (t.prop != nullptr && (t.prop->flags & kUninit))
    return lever(ErrorKind::ReferenceError, std::u16string(cle->view()) + u" n'est pas initialisé");
  if (t.prop == nullptr) {
    // L'INDICE D'UNE Box String : trouver() l'a dit présent sans valeur ; la
    // seule lecture qui la consomme fabrique ici l'unité.
    uint32_t i = 0;
    const Str* s = chaine_de_box(t.porteur);
    if (s != nullptr && indice_de_tableau(cle, i) && i < s->length()) {
      const char16_t u = s->unit_at(i);
      Str* r = heap_.new_string(std::u16string_view(&u, 1));
      if (r == nullptr) return refus_du_tas();
      out = Value::string(r);
      return Step::Next;
    }
  }
  out = t.valeur;
  return Step::Next;
}

// [[Put]] de la case `slot_v` sur `o` (non strict : un refus est SILENCIEUX).
// Rend Next, ou Pushed si un mutateur est en vol (l'étape `etape_appel`).
Step Vm::ecrire(Obj* o, Str* cle, uint32_t slot_v, const Value& receveur, uint32_t etape_appel) {
  const Value v = pile_[slot_v];
  if (o->cell_kind() == CellKind::Arr) {
    Arr* a = static_cast<Arr*>(o);
    if (same_text(cle, atomes_[kLength])) {
      // `length` NON INSCRIPTIBLE (le gel) : ignoré, en non strict -- AVANT la
      // validation de la valeur (ES5.1 §8.12.5 étape 1 : [[CanPut]] d'abord).
      if (!a->length_writable()) return Step::Next;
      // ⚠️ Un objet n'est PAS converti ici (ToNumber pourrait appeler du JS) :
      // refusé nommément, comme une longueur invalide.
      const double d = v.is_object() ? std::nan("") : primitive_en_nombre(v);
      const uint32_t n = to_uint32(d);
      if (static_cast<double>(n) != d) return lever(ErrorKind::RangeError, u"longueur de tableau invalide");
      const bool entier = a->set_length(heap_, n);   // faux : arrêté par un indice non configurable
      (void)entier;                                   // -- silencieux en non strict
      return Step::Next;
    }
    uint32_t i = 0;
    if (indice_de_tableau(cle, i) && i < a->dense().size()) {
      if (!a->put_index(heap_, i, v)) return refus_du_tas();
      return Step::Next;
    }
    // UN INDICE ABSENT (ni dense, ni propriété propre -- une propriété propre prend
    // la règle générale ci-dessous : son mutateur, son `writable`). L'ORDRE EST CELUI
    // D'ES5.1 §8.12.5 : [[CanPut]] (§8.12.4 étapes 3-8) regarde la chaîne -- un
    // mutateur HÉRITÉ est appelé, une donnée héritée non inscriptible bloque --, et
    // SEULEMENT ENSUITE la création (étape 6), qui passe par le [[DefineOwnProperty]]
    // des tableaux (§15.4.5.1 étape 4.b : un indice >= length quand `length` est non
    // inscriptible est refusé). Les refus sont silencieux (non strict).
    if (indice_de_tableau(cle, i) && a->find_own(cle) == nullptr) {
      if (chaine_porte_un_indice(a->prototype())) {
        const Trouve t = trouver(a->prototype(), cle, true);
        if (t.present && t.prop == nullptr && chaine_de_box(t.porteur) != nullptr) return Step::Next;
        if (t.present && t.prop != nullptr) {
          if (t.prop->flags & kAccessor) {
            if (est_fonction(t.prop->setter)) return appel_interne(t.prop->setter, receveur, slot_v, 1, etape_appel);
            return Step::Next;
          }
          if (!(t.prop->flags & kWritable)) return Step::Next;
        }
      }
      if (i >= a->length() && !a->length_writable()) return Step::Next;
      if (!a->extensible()) return Step::Next;
      if (!a->put_index(heap_, i, v)) return refus_du_tas();
      return Step::Next;
    }
  }
  if (const Str* s = chaine_de_box(o)) {
    // `length` et les indices d'une Box String : non inscriptibles -- ignoré (non strict).
    uint32_t i = 0;
    if (same_text(cle, atomes_[kLength]) || (indice_de_tableau(cle, i) && i < s->length())) return Step::Next;
  }
  if (Property* p = o->find_own(cle)) {
    if (p->flags & kAccessor) {
      if (est_fonction(p->setter)) return appel_interne(p->setter, receveur, slot_v, 1, etape_appel);
      return Step::Next;
    }
    if (p->flags & kUninit)
      return lever(ErrorKind::ReferenceError, std::u16string(cle->view()) + u" n'est pas initialisé");
    if (p->flags & kWritable) {
      Heap::note_write(o);
      p->value = v;
      // `arguments[0] = 5` change `a` : l'écriture passe AUSSI par la liaison.
      if (Property* l = liaison_liee(o, cle)) {
        Heap::note_write(static_cast<Args*>(o)->env()->object());
        l->value = v;
      }
      // Une clé d'indice éparse RÉÉCRITE crédite la reprise (12c, ronde 4) : le
      // `shift` générique d'un tableau remué la paie ainsi. `p` n'est plus lu après.
      uint32_t i = 0;
      if (o->cell_kind() == CellKind::Arr && indice_de_tableau(cle, i)) static_cast<Arr*>(o)->crediter_la_reprise(heap_);
    }
    return Step::Next;
  }
  const Trouve t = trouver(o->prototype(), cle, true);
  // HÉRITÉE d'une Box String (`length`, indice) : non inscriptible, l'écriture
  // est ignorée -- et ne crée PAS de propriété propre (ES5.1 §8.12.4 étape 8.b).
  if (t.present && t.prop == nullptr && chaine_de_box(t.porteur) != nullptr) return Step::Next;
  if (t.present && t.prop != nullptr) {
    if (t.prop->flags & kAccessor) {
      if (est_fonction(t.prop->setter)) return appel_interne(t.prop->setter, receveur, slot_v, 1, etape_appel);
      return Step::Next;
    }
    if (!(t.prop->flags & kWritable)) return Step::Next;
  }
  if (!o->extensible()) return Step::Next;
  if (!o->add_own(heap_, cle, v, kDefaultData)) {
    if (o->own_count() >= Obj::kMaxOwnProperties) return lever(ErrorKind::RangeError, u"trop de propriétés sur un objet");
    return refus_du_tas();
  }
  return Step::Next;
}

// PutValue SUR UNE PRIMITIVE (ES5.1 §8.7.2 étapes 1-7, non strict ; le report de
// 11a). O = ToObject(base) n'est jamais fabriqué : ses seules propriétés propres
// sont les virtuelles d'une chaîne (`length`, indices < length), non inscriptibles
// -- [[CanPut]] faux, ignoré. Sinon [[GetProperty]] sur le prototype de la
// primitive : un mutateur hérité est appelé avec `this` = la primitive BRUTE
// (push_frame l'enveloppe pour du code non strict) ; une donnée ou rien : ignoré
// (étape 7, la propriété du temporaire n'est pas observable).
Step Vm::ecrire_sur_primitive(const Value& base, Str* cle, uint32_t slot_v, uint32_t etape_appel) {
  if (base.is_string()) {
    uint32_t i = 0;
    if (same_text(cle, atomes_[kLength]) || (indice_de_tableau(cle, i) && i < base.as_str()->length()))
      return Step::Next;
  }
  const Trouve t = trouver(prototype_primitif(intr_, base), cle, true);
  if (t.present && t.prop != nullptr && (t.prop->flags & kAccessor) && est_fonction(t.prop->setter))
    return appel_interne(t.prop->setter, base, slot_v, 1, etape_appel);
  return Step::Next;
}

bool Vm::can_put_for_natives(Obj* o, const Str* cle) {
  uint32_t i = 0;
  const bool indice = indice_de_tableau(cle, i);
  const bool longueur = same_text(cle, atomes_[kLength]);
  Arr* a = o->cell_kind() == CellKind::Arr ? static_cast<Arr*>(o) : nullptr;
  // Étapes 1-2 : la propriété PROPRE, virtuelles comprises.
  if (a != nullptr) {
    if (longueur) return a->length_writable();
    if (indice && i < a->dense().size()) return true;
  }
  if (const Str* s = chaine_de_box(o); s != nullptr && (longueur || (indice && i < s->length()))) return false;
  if (const Property* p = o->find_own(cle)) {
    if (p->flags & kAccessor) return !p->setter.is_undefined();
    return (p->flags & kWritable) != 0;
  }
  // Étapes 3-8 : l'HÉRITÉE ([[GetProperty]] du prototype ; absente si nul).
  const Trouve t = trouver(o->prototype(), cle, true);
  if (t.present && t.prop != nullptr && (t.prop->flags & kAccessor)) return !t.prop->setter.is_undefined();   // 5
  bool inscriptible = true;
  if (t.present) {
    if (t.prop != nullptr) inscriptible = (t.prop->flags & kWritable) != 0;
    else if (chaine_de_box(t.porteur) != nullptr) inscriptible = false;   // `length`, unité : non inscriptibles
    else if (longueur) inscriptible = static_cast<Arr*>(t.porteur)->length_writable();   // `length` d'un Arr hérité
  }
  if (!o->extensible() || !inscriptible) return false;   // 4, 8.a-b
  // La CRÉATION passe par le [[DefineOwnProperty]] des tableaux (§15.4.5.1 4.b).
  return !(a != nullptr && indice && i >= a->length() && !a->length_writable());
}

// [[Delete]] : 1 = vrai, 0 = faux (non configurable), -1 = plafond du tas,
// -2 = la queue déspécialisée dépasserait kMaxOwnProperties (RangeError, la
// même borne et la même issue qu'ecrire()).
int Vm::supprimer(Obj* o, Str* cle) {
  if (o->cell_kind() == CellKind::Arr) {
    Arr* a = static_cast<Arr*>(o);
    if (same_text(cle, atomes_[kLength])) return 0;
    uint32_t i = 0;
    if (indice_de_tableau(cle, i) && i < a->dense().size()) {
      if (a->own_count() + (a->dense().size() - i - 1) > Obj::kMaxOwnProperties) return -2;
      return a->remove_index(heap_, i) ? 1 : -1;
    }
  }
  if (const Str* s = chaine_de_box(o)) {
    uint32_t i = 0;   // `length` et les indices d'une Box String : non configurables
    if (same_text(cle, atomes_[kLength]) || (indice_de_tableau(cle, i) && i < s->length())) return 0;
  }
  if (o->find_own(cle) == nullptr) return 1;
  const bool lie = liaison_liee(o, cle) != nullptr;
  if (!o->remove_own(cle)) return 0;
  if (lie) {
    // `delete arguments[i]` DÉLIE l'indice (ES5.1 §10.6, [[Delete]]) : une
    // écriture ultérieure ne touche plus le paramètre.
    uint32_t i = 0;
    const bool indice = indice_de_tableau(cle, i);
    assert(indice);
    (void)indice;
    static_cast<Args*>(o)->unmap(i);
  }
  return 1;
}

Str* Vm::en_chaine(const Value& v) {
  switch (v.js_type()) {
    case Type::Undefined: return atomes_[kUndefined];
    case Type::Null: return atomes_[kNull];
    case Type::Bool: return atomes_[v.as_bool() ? kTrue : kFalse];
    case Type::Number: return heap_.new_string(nombre_en_texte(v.as_number()));
    case Type::String: return v.as_str();
    case Type::Object:
    case Type::Function: break;
  }
  assert(false && "en_chaine sur un objet : ToPrimitive n'est pas passé");
  return nullptr;
}

Value Vm::typeof_de(const Value& v) {
  switch (v.js_type()) {
    case Type::Undefined: return Value::string(atomes_[kUndefined]);
    case Type::Null:
    case Type::Object: return Value::string(atomes_[kObject]);
    case Type::Bool: return Value::string(atomes_[kBoolean]);
    case Type::Number: return Value::string(atomes_[kNumber]);
    case Type::String: return Value::string(atomes_[kString]);
    case Type::Function: return Value::string(atomes_[kFunction]);
  }
  return Value::string(atomes_[kUndefined]);
}

// ToPrimitive DE LA CASE `slot` (ES5.1 §8.12.8 et §9.1), ÉCRITE EN PLACE.
// CINQ étapes par opérande (kEtapesConversion) -- chaque appel de JavaScript
// est une étape REPRENABLE à lui seul, parce que [[DefaultValue]] fait un
// [[Get]] (un ACCESSEUR valueOf/toString est appelé) PUIS un appel :
//   0 = rien d'essayé ;
//   1 = l'accesseur du PREMIER essai en vol (il rendra la méthode dans `recu`) ;
//   2 = la méthode du premier essai en vol (elle rendra la valeur) ;
//   3 = l'accesseur du SECOND essai en vol ;  4 = la méthode du second essai en vol.
// Premier essai : valueOf (toString si hint_string) ; second : l'autre.
// ⚠️ UNE INSTRUCTION QUI CONVERTIT DEUX OPÉRANDES (Add, Lt…) CODE L'ÉTAPE PAR
// OPÉRANDE : 0-4 pour le premier, 5-9 pour le second -- c'est ce qui garantit
// l'ordre de la SOURCE (D.2 m26) et qu'une conversion, un accesseur ou un
// appel déjà faits ne sont jamais rejoués.
Step Vm::to_primitive(uint32_t slot, bool hint_string) {
  Frame& f = trames_.back();
  if (!pile_[slot].is_object()) return Step::Next;
  const uint32_t locale = f.etape % kEtapesConversion;
  const uint32_t base = f.etape - locale;
  bool premier = true;
  Value m;
  bool m_connue = false;   // vrai : la méthode de l'essai courant est dans `m`
  assert(locale < kEtapesConversion);
  // ⚠️ `recu` EST CONSOMMÉ CI-DESSOUS (vidé), puis un appel interne ou une
  // TypeError ALLOUENT. Si ce refus rend Retry, l'instruction se réexécute À
  // LA MÊME ÉTAPE (appel_interne() a remis la sienne) : elle doit retrouver
  // `recu` tel qu'elle l'a lu, sinon l'étape 1 ou 3 prendrait undefined pour
  // la méthode rendue par l'accesseur, et l'étape 2 ou 4 pour la valeur
  // rendue par la méthode -- une conversion PERDUE en silence (§9.2).
  const Value recu_lu = f.recu;
  auto rendre = [this, &recu_lu](Step st) {
    if (st == Step::Retry) trames_.back().recu = recu_lu;   // aucune trame poussée : c'est la nôtre
    return st;
  };
  if (locale == 1 || locale == 3) {
    // RETOUR D'UN ACCESSEUR : la méthode de l'essai est dans `recu`.
    premier = locale == 1;
    m = f.recu;
    f.recu = Value();
    m_connue = true;
  } else if (locale == 2 || locale == 4) {
    // RETOUR D'UNE MÉTHODE : une primitive est écrite EN PLACE ; un objet
    // fait passer au second essai, ou lever après le second.
    if (!f.recu.is_object()) {
      pile_[slot] = f.recu;
      f.recu = Value();
      return Step::Next;
    }
    f.recu = Value();
    if (locale == 4) return rendre(lever(ErrorKind::TypeError, u"conversion en primitive impossible"));
    premier = false;
  }   // locale 0 : rien d'essayé
  for (;;) {
    if (!m_connue) {
      const Atome nom = (premier != hint_string) ? kValueOf : kToString;
      const Trouve t = trouver(pile_[slot].as_obj(), atomes_[nom], true);
      if (t.present && t.prop != nullptr && (t.prop->flags & kAccessor)) {
        if (est_fonction(t.prop->getter))   // `f` pend après : rien après
          return rendre(appel_interne(t.prop->getter, pile_[slot], sp_, 0, base + (premier ? 1u : 3u)));
        m = Value();
      } else {
        m = (t.present && !(t.prop != nullptr && (t.prop->flags & kUninit))) ? t.valeur : Value();
      }
    }
    if (est_fonction(m)) return rendre(appel_interne(m, pile_[slot], sp_, 0, base + (premier ? 2u : 4u)));
    if (!premier) return rendre(lever(ErrorKind::TypeError, u"conversion en primitive impossible"));
    premier = false;
    m_connue = false;
  }
}

// --- les gestionnaires ----------------------------------------------------------

// GetName, GetNameCall, TypeofName. Recherche par NATURE de maillon (§5.4) :
// déclaratif -> propriété PROPRE seule ; global et `with` -> avec prototypes.
Step Vm::op_nom(Op op, Str* nom) {
  Frame& f = trames_.back();
  if (f.etape == 1) {
    // RETOUR DE L'ACCESSEUR : la valeur est dans `recu`. AUCUNE seconde
    // recherche -- le getter a pu changer la chaîne (se supprimer, par
    // exemple) ; la base de la référence a été fixée AVANT l'appel (ES5.1
    // §11.2.3 : GetBase précède GetValue) et TENUE SUR LA PILE, qui
    // l'enracine pendant que le getter tourne.
    const Value v = f.recu;
    f.recu = Value();
    if (op == Op::GetNameCall) {
      const Value base = pile_[sp_ - 1];   // poussée avant l'appel
      pile_[sp_ - 1] = v;
      pile_[sp_++] = base;
    } else {
      pile_[sp_++] = op == Op::TypeofName ? typeof_de(v) : v;
    }
    return Step::Next;
  }
  Env* ou = nullptr;
  Trouve t;
  for (Env* e = f.env; e != nullptr; e = e->parent()) {
    t = trouver(e->object(), nom, e->env_kind() != EnvKind::Declarative);
    if (t.present) {
      ou = e;
      break;
    }
  }
  // `with (o) { f() }` : `this` = o (§5.4, troisième colonne) ; un appel
  // résolu ailleurs reçoit undefined, que push_frame fait global.
  const Value base = (ou != nullptr && ou->env_kind() == EnvKind::With) ? objet(ou->object()) : Value();
  Value v;
  if (ou == nullptr) {
    if (op == Op::TypeofName) {
      pile_[sp_++] = Value::string(atomes_[kUndefined]);
      return Step::Next;
    }
    // LE REFUS NOMMÉ (§12.2) : un global postérieur à ES5.1 le dit (`Map`).
    if (const NomConnu* k = nom_connu(Value(), nom))
      return lever(ErrorKind::ReferenceError, u"`" + std::u16string(nom->view()) + u"` n'existe pas au jalon 3 (" +
                                                  std::u16string(k->edition) + u")");
    return lever(ErrorKind::ReferenceError, std::u16string(nom->view()) + u" n'est pas défini");
  } else if (t.prop != nullptr && (t.prop->flags & kUninit)) {
    return lever(ErrorKind::ReferenceError, std::u16string(nom->view()) + u" n'est pas initialisé");
  } else if (t.prop != nullptr && (t.prop->flags & kAccessor)) {
    if (est_fonction(t.prop->getter)) {
      // GetNameCall : la base est poussée AVANT l'appel (l'étape 1 la relit
      // là) ; l'appelé prend sa pile au-dessus. Un échec SANS appel la retire.
      const bool tenir = op == Op::GetNameCall;
      if (tenir) pile_[sp_++] = base;
      const Step st = appel_interne(t.prop->getter, objet(ou->object()), sp_, 0, 1);
      if (tenir && st != Step::Pushed && st != Step::Returned) --sp_;
      return st;
    }
    v = Value();
  } else {
    v = t.valeur;
  }
  // Trois opcodes seulement arrivent ici (executer) : nommés, sans `default:`.
  if (op == Op::TypeofName) {
    pile_[sp_++] = typeof_de(v);
  } else if (op == Op::GetNameCall) {
    pile_[sp_++] = v;
    pile_[sp_++] = base;
  } else {
    assert(op == Op::GetName);
    pile_[sp_++] = v;
  }
  return Step::Next;
}

// SetName : v -> v. Introuvable : crée une globale (non strict, §5.3).
Step Vm::op_set_name(Str* nom) {
  Frame& f = trames_.back();
  if (f.etape == 1) {   // le mutateur est revenu ; la valeur est restée sur la pile
    f.recu = Value();
    return Step::Next;
  }
  for (Env* e = f.env; e != nullptr; e = e->parent()) {
    Obj* o = e->object();
    if (e->env_kind() == EnvKind::Declarative) {
      if (Property* p = o->find_own(nom)) {
        if (p->flags & kUninit)
          return lever(ErrorKind::ReferenceError, std::u16string(nom->view()) + u" n'est pas initialisé");
        if (p->flags & kConst)
          return lever(ErrorKind::TypeError, std::u16string(nom->view()) + u" est une constante");
        if (p->flags & kWritable) {   // non inscriptible : ignoré (non strict)
          Heap::note_write(o);
          p->value = pile_[sp_ - 1];
        }
        return Step::Next;
      }
      continue;
    }
    if (trouver(o, nom, true).present) return ecrire(o, nom, sp_ - 1, objet(o), 1);
  }
  return ecrire(global_, nom, sp_ - 1, Value::object(global_), 1);
}

// GetElem (o k -> v), SetElem (o k v -> v), DeleteElem (o k -> b). La clé
// calculée est convertie EN PLACE (ToPrimitive, indication chaîne) aux étapes
// 0-4 ; l'étape 5 la dit faite ; l'étape 6 attend un accesseur.
Step Vm::op_elem(Op op) {
  const uint32_t base = (op == Op::SetElem) ? sp_ - 3 : sp_ - 2;
  const uint32_t kslot = base + 1;
  if (trames_.back().etape == kEtapesConversion + 1) {
    Frame& f = trames_.back();
    if (op == Op::GetElem) pile_[base] = f.recu;
    else pile_[base] = pile_[sp_ - 1];
    f.recu = Value();
    sp_ = base + 1;
    return Step::Next;
  }
  const Value o = pile_[base];
  if (o.is_nullish()) {
    const std::u16string k = pile_[kslot].is_object() ? std::u16string(u"une propriété") : decrire(pile_[kslot]);
    if (op == Op::GetElem) return lever(ErrorKind::TypeError, u"impossible de lire " + k + u" de " + decrire(o));
    if (op == Op::SetElem) return lever(ErrorKind::TypeError, u"impossible d'écrire " + k + u" sur " + decrire(o));
    return lever(ErrorKind::TypeError, u"impossible de supprimer " + k + u" de " + decrire(o));
  }
  if (trames_.back().etape < kEtapesConversion) {
    const Step st = to_primitive(kslot, true);
    if (st != Step::Next) return st;
    trames_.back().etape = kEtapesConversion;   // la clé est convertie
  }
  const Value k = pile_[kslot];
  // LE CHEMIN DIRECT : un tableau indexé par un nombre, dans sa partie dense.
  uint32_t i = 0;
  if (o.is_object() && o.as_obj()->cell_kind() == CellKind::Arr && k.is_number() &&
      nombre_indice(k.as_number(), i)) {
    Arr* a = static_cast<Arr*>(o.as_obj());
    if (i < a->dense().size() && op != Op::DeleteElem) {
      if (op == Op::GetElem) {
        pile_[base] = a->dense()[i];
      } else {
        Heap::note_write(a);
        a->dense()[i] = pile_[sp_ - 1];
        pile_[base] = pile_[sp_ - 1];
      }
      sp_ = base + 1;
      return Step::Next;
    }
    // L'AJOUT EN QUEUE (`a[a.length] = v`, `a[i] = v` en remplissage
    // séquentiel) sur un tableau EXTENSIBLE : put_index directement, SANS
    // fabriquer la clé décimale (revue finale, I3). C'est le chemin
    // qu'ecrire() prendrait -- un indice >= dense().size() sur un tableau
    // extensible va à put_index --, et put_index retombe lui-même sur la
    // propriété à clé décimale si un indice épars >= i existe déjà.
    // ⚠️ UN TABLEAU NON EXTENSIBLE N'Y PASSE PAS : il peut porter une
    // propriété éparse PROPRE de clé i (posée avant le gel), qu'ecrire()
    // écrit et que ce chemin ignorerait -- il prend le chemin ordinaire.
    // ⚠️ ÉQUIVALENT À ecrire() TANT QUE le tableau ne porte AUCUNE clé d'indice
    // propre (has_index_keys, 12b) : defineProperty peut en poser une AU-DELÀ de la
    // partie dense -- `defineProperty(a, a.length, {get: …})` --, et put_index
    // écrirait alors la VALEUR d'un accesseur au lieu d'appeler son mutateur. Avec
    // une clé d'indice propre, le chemin ordinaire. put_index échoue sans rien
    // écrire : Retry.
    // ⚠️ ET `length` INSCRIPTIBLE (11c) : sinon un indice >= length est refusé
    // (ES5.1 §15.4.5.1 étape 4.b), ce qu'ecrire() fait.
    // ⚠️ ET AUCUN INDICE SUR LA CHAÎNE DE PROTOTYPES (12b, décision contestée n° 4) :
    // sinon un mutateur hérité doit être appelé, ou une donnée héritée non
    // inscriptible bloquer l'écriture (ES5.1 §8.12.5) -- ce qu'ecrire() fait.
    if (op == Op::SetElem && i == a->dense().size() && a->extensible() && a->length_writable() &&
        !a->has_index_keys() && !chaine_porte_un_indice(a->prototype())) {
      if (!a->put_index(heap_, i, pile_[sp_ - 1])) return refus_du_tas();
      pile_[base] = pile_[sp_ - 1];
      sp_ = base + 1;
      return Step::Next;
    }
  }
  Str* cle = en_chaine(k);
  if (cle == nullptr) return refus_du_tas();
  // Trois opcodes seulement arrivent ici (executer) : nommés, sans `default:`.
  if (op == Op::GetElem) {
    Value out;
    const Step st = lire(o, cle, kEtapesConversion + 1, out);
    if (st != Step::Next) return st;
    pile_[base] = out;
  } else if (op == Op::SetElem) {
    const Step st = o.is_object() ? ecrire(o.as_obj(), cle, sp_ - 1, o, kEtapesConversion + 1)
                                  : ecrire_sur_primitive(o, cle, sp_ - 1, kEtapesConversion + 1);
    if (st != Step::Next) return st;
    pile_[base] = pile_[sp_ - 1];
  } else {
    assert(op == Op::DeleteElem);
    bool r = true;
    if (o.is_object()) {
      const int s = supprimer(o.as_obj(), cle);
      if (s < 0) return echec_suppression(s);
      r = s == 1;
    }
    pile_[base] = Value::boolean(r);
  }
  sp_ = base + 1;
  return Step::Next;
}

// LES OPÉRATEURS À DEUX OPÉRANDES QUI CONVERTISSENT : ToPrimitive de la
// GAUCHE (étapes 0-4) PUIS de la DROITE (5-9) -- l'ordre de la SOURCE, y
// compris pour `>` et `<=` (D.2 m26 : `a > b` n'est PAS « b < a » évalué).
Step Vm::op_binaire(Op op) {
  const uint32_t ga = sp_ - 2, dr = sp_ - 1;
  if (trames_.back().etape < kEtapesConversion) {
    const Step st = to_primitive(ga, false);
    if (st != Step::Next) return st;
    trames_.back().etape = kEtapesConversion;   // la gauche est convertie
  }
  {
    const Step st = to_primitive(dr, false);
    if (st != Step::Next) return st;
  }
  const Value x = pile_[ga], y = pile_[dr];
  Value r;
  if (op == Op::Add && (x.is_string() || y.is_string())) {
    Str* sx = en_chaine(x);
    Str* sy = sx == nullptr ? nullptr : en_chaine(y);
    if (sx == nullptr || sy == nullptr) return refus_du_tas();
    if (sx->length() + sy->length() > Str::kMaxLength)
      return lever(ErrorKind::RangeError, u"chaîne trop longue");
    std::u16string s;
    s.reserve(sx->length() + sy->length());
    s.append(sx->view());
    s.append(sy->view());
    Str* z = heap_.new_string(s);
    if (z == nullptr) return refus_du_tas();
    r = Value::string(z);
  } else if ((op == Op::Lt || op == Op::Gt || op == Op::Le || op == Op::Ge) && x.is_string() && y.is_string()) {
    const std::u16string_view a = x.as_str()->view(), b = y.as_str()->view();   // unités de code
    const int c = a.compare(b);
    r = Value::boolean(op == Op::Lt ? c < 0 : op == Op::Gt ? c > 0 : op == Op::Le ? c <= 0 : c >= 0);
  } else {
    const double a = primitive_en_nombre(x), b = primitive_en_nombre(y);
    const uint32_t s = to_uint32(b) & 31u;
    switch (op) {
      case Op::Add: r = Value::number(a + b); break;
      case Op::Sub: r = Value::number(a - b); break;
      case Op::Mul: r = Value::number(a * b); break;
      case Op::Div: r = Value::number(a / b); break;
      case Op::Mod: r = Value::number(std::fmod(a, b)); break;
      case Op::Shl:
        r = Value::number(static_cast<int32_t>(static_cast<uint32_t>(to_int32(a)) << s));
        break;
      case Op::Shr: r = Value::number(to_int32(a) >> s); break;
      case Op::Ushr: r = Value::number(to_uint32(a) >> s); break;
      case Op::BitAnd: r = Value::number(to_int32(a) & to_int32(b)); break;
      case Op::BitOr: r = Value::number(to_int32(a) | to_int32(b)); break;
      case Op::BitXor: r = Value::number(to_int32(a) ^ to_int32(b)); break;
      // NaN : les quatre rendent faux -- la comparaison IEEE le fait.
      case Op::Lt: r = Value::boolean(a < b); break;
      case Op::Gt: r = Value::boolean(a > b); break;
      case Op::Le: r = Value::boolean(a <= b); break;
      case Op::Ge: r = Value::boolean(a >= b); break;
      // ⚠️ PAS de `default:` : chaque autre opcode est NOMMÉ ici -- un opcode
      // neuf ne compile pas sans qu'on décide s'il appartient à ce calcul.
      case Op::Undef: case Op::Null: case Op::True: case Op::False: case Op::Const: case Op::Pop:
      case Op::Dup: case Op::Dup2: case Op::Insert: case Op::GetName: case Op::GetNameCall:
      case Op::TypeofName: case Op::SetName: case Op::DeleteName: case Op::DeclLexical:
      case Op::InitLexical: case Op::GetProp: case Op::SetProp: case Op::GetElem: case Op::SetElem:
      case Op::DeleteProp: case Op::DeleteElem: case Op::In: case Op::InstanceOf: case Op::Neg:
      case Op::ToNumber: case Op::BitNot: case Op::Not: case Op::Typeof: case Op::Inc:
      case Op::Dec: case Op::ToStringOp: case Op::Eq: case Op::Ne: case Op::StrictEq:
      case Op::StrictNe: case Op::Jump: case Op::JumpIfFalse: case Op::JumpIfTrue:
      case Op::JumpIfFalseKeep: case Op::JumpIfTrueKeep: case Op::Call: case Op::CallEval:
      case Op::New: case Op::Return: case Op::Throw: case Op::This: case Op::NewObject:
      case Op::NewArray: case Op::InitElem: case Op::SetArrayLength: case Op::InitProp:
      case Op::InitGetter: case Op::InitSetter: case Op::Closure: case Op::PushBlockScope:
      case Op::PushWith: case Op::PopScope: case Op::TryBegin: case Op::TryEnd:
      case Op::PushCatchScope: case Op::ForInPrepare: case Op::ForInNext: case Op::SetCompletion:
      case Op::End: case Op::RenewBlockScope: case Op::Tremplin: case Op::CallIntrinsic: case Op::NewRegex:
      case Op::kCount:
        assert(false && "op_binaire : opcode inattendu");
        break;
    }
  }
  pile_[ga] = r;
  --sp_;
  return Step::Next;
}

// == et != (ES5.1 §11.9.3). Au plus UNE conversion d'objet a lieu (un objet
// face à un nombre ou une chaîne ; deux objets se comparent par identité) :
// les étapes 0-4 suffisent. Un booléen devient un nombre EN PLACE.
Step Vm::op_egal(bool negation) {
  const uint32_t ga = sp_ - 2, dr = sp_ - 1;
  bool r = false;
  for (;;) {
    const Value x = pile_[ga], y = pile_[dr];
    if (x.js_type() == y.js_type() || (x.is_object() && y.is_object())) {
      r = strict_equals(x, y);
    } else if (x.is_nullish() && y.is_nullish()) {
      r = true;
    } else if (x.is_number() && y.is_string()) {
      r = x.as_number() == texte_en_nombre(y.as_str()->view());
    } else if (x.is_string() && y.is_number()) {
      r = texte_en_nombre(x.as_str()->view()) == y.as_number();
    } else if (x.is_bool()) {
      pile_[ga] = Value::number(x.as_bool() ? 1 : 0);
      continue;
    } else if (y.is_bool()) {
      pile_[dr] = Value::number(y.as_bool() ? 1 : 0);
      continue;
    } else if ((x.is_string() || x.is_number()) && y.is_object()) {
      const Step st = to_primitive(dr, false);
      if (st != Step::Next) return st;
      continue;
    } else if (x.is_object() && (y.is_string() || y.is_number())) {
      const Step st = to_primitive(ga, false);
      if (st != Step::Next) return st;
      continue;
    } else {
      r = false;
    }
    break;
  }
  pile_[ga] = Value::boolean(negation ? !r : r);
  --sp_;
  return Step::Next;
}

// Call (f this a1…an -> r) et New (F a1…an -> o). ⚠️ UN APPEL ORDINAIRE REND
// Next : la trame poussée rendra sa valeur dans la case de l'appelé (dest), et
// l'appelant CONTINUE après son Call -- rien n'est rejoué.
Step Vm::op_appel(Op op, uint32_t argc) {
  const bool nouveau = op == Op::New;
  const uint32_t base = sp_ - argc - (nouveau ? 1u : 2u);
  const Value fn = pile_[base];
  if (!est_fonction(fn)) {
    if (nouveau) return lever(ErrorKind::TypeError, decrire(fn) + u" n'est pas un constructeur");
    return lever(ErrorKind::TypeError,
                 message_non_fonction(fn, pile_[base + 1], trames_.back().chunk->callee_name_at(ip_)));
  }
  Fun* f = static_cast<Fun*>(fn.as_obj());
  if (!nouveau) return appeler(f, pile_[base + 1], base + 2, argc, RetourVers::Pile, base);
  // [F][args] : aucune case de receveur. appeler() décide du [[Construct]] par
  // forme (SWITCH EXHAUSTIF) : un script fabrique son objet (construire_script),
  // un natif le porte dans sa ligne (`construire`), une Bound se déplie vers sa
  // cible, l'intrinsèque Function construit comme elle appelle ; `eval`, `call`,
  // `apply` et une fléchée n'en ont pas (ES5.1 §15 : « sauf mention contraire »).
  return appeler(f, Value(), base + 1, argc, RetourVers::Construit, base);
}

// LE REFUS NOMMÉ (§5.2, §12.2). ⚠️ LA SEULE LECTURE DE LA TABLE DES NOMS CONNUS : elle
// ne sert qu'à RÉDIGER un message -- aucune souche n'est posée, `'find' in
// Array.prototype` reste faux et un polyfill s'installe.
const NomConnu* Vm::nom_connu(const Value& receveur, const Str* nom) const {
  for (const NomConnu& k : kNomsConnus) {
    if (k.nom != nom->view()) continue;
    if (k.porteur == Porteur::Global) {
      if (receveur.is_undefined()) return &k;
      continue;
    }
    const Obj* cible = porteurs_[static_cast<size_t>(k.porteur)];
    if (cible == nullptr || receveur.is_nullish()) continue;
    if (!porteur_est_un_prototype(k.porteur)) {
      if (receveur.as_cell() == cible) return &k;
      continue;
    }
    const Obj* x = receveur.is_object() || est_fonction(receveur) ? receveur.as_obj()
                                                                   : prototype_primitif(intr_, receveur);
    for (; x != nullptr; x = x->prototype())
      if (x == cible) return &k;
  }
  return nullptr;
}

std::u16string Vm::message_non_fonction(const Value& fn, const Value& receveur, const Str* nom) const {
  if (nom == nullptr) return decrire(fn) + u" n'est pas une fonction";   // le message de la phase A
  // « N'existe pas » seulement si l'appelé est ABSENT (undefined) : une valeur posée par la
  // page sous un nom connu (`String.prototype.repeat = 7`) existe -- c'est une TypeError ordinaire.
  if (const NomConnu* k = fn.is_undefined() ? nom_connu(receveur, nom) : nullptr) {
    const std::u16string_view porteur = kNomsDePorteurs[static_cast<size_t>(k->porteur)].affiche;
    const std::u16string qui = porteur.empty() ? std::u16string(k->nom)
                                               : std::u16string(porteur) + u"." + std::u16string(k->nom);
    return u"`" + qui + u"` n'existe pas au jalon 3 (" + std::u16string(k->edition) + u")";
  }
  return u"`" + std::u16string(nom->view()) + u"` n'est pas une fonction";
}

// ForInPrepare : o -> o clés 0. Les noms ÉNUMÉRABLES, prototypes compris,
// SANS DOUBLON ; une propriété propre NON énumérable masque une héritée.
//
// ⚠️ LA PARTIE DENSE DE DÉPART EST PARESSEUSE (revue finale, I4). Les
// indices 0..D-1 d'un tableau (sa partie dense) ou d'une chaîne ne sont PAS
// fabriqués ici -- un million de clés décimales en UNE instruction, sans
// point de sûreté --, mais un à un par ForInNext. D, relevé ICI, est rangé
// en tête du tableau de clés : `clés[0] = D`, puis les clés ordinaires.
// L'ordre est inchangé : les indices denses d'abord, puis les propriétés
// propres, puis la chaîne des prototypes.
//
// ⚠️ CE QUI RESTE PROPORTIONNEL DANS CETTE INSTRUCTION (déclaré au §15.2 et
// au §9.2) : les propriétés PROPRES de chaque maillon, et la partie dense
// d'un tableau qui sert de PROTOTYPE (rare : `F.prototype = [...]`), sont
// relevées en bloc. Borné par le plafond du tas -- les clés y sont déjà --
// et l'ensemble de dédoublonnage est CHARGÉ au tas pour sa durée.
Step Vm::op_for_in_prepare() {
  const Value v = pile_[sp_ - 1];
  Arr* cles = heap_.new_array(intr_.array_proto);
  if (cles == nullptr) return refus_du_tas();
  Obj* depart = nullptr;
  uint32_t d = 0;   // la partie dense paresseuse : indices 0..d-1
  if (v.is_string()) {
    d = static_cast<uint32_t>(v.as_str()->length());
    depart = intr_.string_proto;
  } else if (v.is_object()) {
    depart = v.as_obj();
    if (depart->cell_kind() == CellKind::Arr) d = static_cast<uint32_t>(static_cast<Arr*>(depart)->dense().size());
    // Une Box String se parcourt comme sa chaîne : [0, length) toujours présent.
    else if (const Str* s = chaine_de_box(depart)) d = static_cast<uint32_t>(s->length());
  } else if (!v.is_nullish()) {
    depart = prototype_primitif(intr_, v);
  }
  if (!cles->put_index(heap_, 0, Value::number(d))) return refus_du_tas();
  // L'ENSEMBLE DE DÉDOUBLONNAGE, CHARGÉ : une vue par nom propre de la
  // chaîne, plus les indices denses des tableaux-prototypes.
  // kOctetsParVue majore un nœud de std::unordered_set (lien, vue, hachage)
  // plus sa case dans la table des seaux (reserve() : pas de rehachage).
  constexpr size_t kOctetsParVue = 64;
  size_t attendues = 1;
  for (Obj* x = depart; x != nullptr; x = x->prototype()) {
    attendues += x->own_count() + 1;
    if (x != depart && x->cell_kind() == CellKind::Arr) attendues += static_cast<Arr*>(x)->dense().size();
    if (x != depart) {
      if (const Str* s = chaine_de_box(x)) attendues += s->length();
    }
  }
  if (!heap_.charge(attendues * kOctetsParVue)) return refus_du_tas();
  struct Decharge {
    Heap& h;
    size_t octets;
    ~Decharge() { h.decharge(octets); }
  } decharge{heap_, attendues * kOctetsParVue};
  // Des vues sur des Str VIVANTES : aucune collecte dans une instruction (§9.2).
  std::unordered_set<std::u16string_view> vues;
  vues.reserve(attendues);
  uint32_t n = 1;
  // Un nom d'un PROTOTYPE masqué par un indice dense de départ : l'indice
  // n'est pas dans `vues` (il n'est pas fabriqué), on le reconnaît au texte.
  auto masque_par_le_dense = [&](const Str* k) {
    uint32_t j = 0;
    return indice_de_tableau(k, j) && j < d;
  };
  auto voir = [&](Str* k, bool enumerable) -> bool {
    if (masque_par_le_dense(k) || !vues.insert(k->view()).second || !enumerable) return true;
    return cles->put_index(heap_, n++, Value::string(k));
  };
  for (Obj* x = depart; x != nullptr; x = x->prototype()) {
    if (x->cell_kind() == CellKind::Arr) {
      Arr* a = static_cast<Arr*>(x);
      if (x != depart) {   // le reliquat déclaré : un tableau-prototype, en bloc
        for (uint32_t i = 0; i < a->dense().size(); ++i) {
          Str* k = heap_.new_string(large(std::to_string(i)));
          if (k == nullptr || !voir(k, true)) return refus_du_tas();
        }
      }
      if (!voir(atomes_[kLength], false)) return refus_du_tas();
    }
    if (const Str* s = chaine_de_box(x)) {   // le même régime qu'un tableau
      if (x != depart) {   // une Box String prototype : ses indices, en bloc
        for (uint32_t i = 0; i < s->length(); ++i) {
          Str* k = heap_.new_string(large(std::to_string(i)));
          if (k == nullptr || !voir(k, true)) return refus_du_tas();
        }
      }
      if (!voir(atomes_[kLength], false)) return refus_du_tas();
    }
    // UN SEUL ORDRE avec Object.keys (décision contestée n° 2 (d)) : les clés
    // d'indice en ordre numérique, puis les autres en ordre d'insertion. Le point
    // de coupure ne sert pas ici : `length` n'est pas énumérable.
    size_t nb_indices = 0;
    for (uint32_t j : x->own_keys_in_order(nb_indices)) {
      const Property& p = x->own_at(j);
      if (!voir(p.key, (p.flags & kEnumerable) && !(p.flags & kUninit))) return refus_du_tas();
    }
  }
  pile_[sp_] = Value::object(cles);
  pile_[sp_ + 1] = Value::number(0);
  sp_ += 2;
  return Step::Next;
}

// ForInNext : o clés i -> o clés i+1 k, ou saut à `sortie` (pile inchangée,
// le compilateur dépile les trois). Une clé SUPPRIMÉE entre-temps est sautée.
//
// `i` parcourt d'abord les indices denses paresseux [0, D), puis les clés
// ordinaires (clés[1 + i - D]). UNE clé examinée par instruction : une clé
// sautée (supprimée) RÉEXÉCUTE l'instruction (pc rembobiné sur ip_), donc le
// point de sûreté passe entre deux sauts -- mille clés supprimées ne font
// pas une instruction de mille recherches.
Step Vm::op_for_in_next(uint32_t sortie) {
  const Value o = pile_[sp_ - 3];
  Arr* cles = static_cast<Arr*>(pile_[sp_ - 2].as_obj());
  const uint32_t i = static_cast<uint32_t>(pile_[sp_ - 1].as_number());
  const uint32_t d = static_cast<uint32_t>(cles->dense()[0].as_number());
  const size_t total = static_cast<size_t>(d) + cles->dense().size() - 1;
  if (i >= total) {
    trames_.back().pc = sortie;
    return Step::Next;
  }
  Str* cle = nullptr;
  bool encore = false;
  if (i < d) {
    // UN INDICE DENSE, FABRIQUÉ À LA DEMANDE. Toujours là pour une chaîne
    // (immuable) et pour un indice encore dans la partie dense ; sinon (la
    // partie dense a rétréci : `delete`, `length`), la recherche ordinaire.
    const bool dense_encore =
        o.is_string() || (o.is_object() && o.as_obj()->cell_kind() == CellKind::Arr &&
                          i < static_cast<Arr*>(o.as_obj())->dense().size());
    cle = heap_.new_string(large(std::to_string(i)));
    // AVANT d'avancer le curseur : un Retry réexécute la MÊME clé (avancé
    // d'abord, le rejeu sauterait l'indice i en silence).
    if (cle == nullptr) return refus_du_tas();
    encore = dense_encore || (o.is_object() && trouver(o.as_obj(), cle, true).present);
  } else {
    cle = cles->dense()[1 + (i - d)].as_str();
    uint32_t j = 0;
    if (o.is_string()) {
      encore = (indice_de_tableau(cle, j) && j < o.as_str()->length()) ||
               trouver(intr_.string_proto, cle, true).present;
    } else if (o.is_object()) {
      encore = trouver(o.as_obj(), cle, true).present;
    } else {
      encore = trouver(prototype_primitif(intr_, o), cle, true).present;
    }
  }
  pile_[sp_ - 1] = Value::number(i + 1);   // plus rien n'alloue : le curseur avance
  if (!encore) {
    trames_.back().pc = ip_;   // sautée : la MÊME instruction, après le point de sûreté
    return Step::Next;
  }
  pile_[sp_++] = Value::string(cle);
  return Step::Next;
}

// --- le switch exhaustif ----------------------------------------------------------

Step Vm::executer(Op op) {
  // Aucune instruction n'empile plus de deux valeurs : le débordement est
  // une RangeError rattrapable (§9.1, §19.1), jamais une écriture hors pile.
  if (sp_ + 3 > kMaxStack) return lever(ErrorKind::RangeError, u"pile d'exécution épuisée");
  Frame& f = trames_.back();
  const Chunk* ch = f.chunk;
  const uint32_t ip = ip_;
  auto u32 = [ch, ip] { return lire_u32(ch, ip + 1); };
  auto nom = [ch, ip] { return ch->constantes[lire_u32(ch, ip + 1)].as_str(); };
  switch (op) {
    case Op::Undef: pile_[sp_++] = Value(); return Step::Next;
    case Op::Null: pile_[sp_++] = Value::null(); return Step::Next;
    case Op::True: pile_[sp_++] = Value::boolean(true); return Step::Next;
    case Op::False: pile_[sp_++] = Value::boolean(false); return Step::Next;
    case Op::Const: pile_[sp_++] = ch->constantes[u32()]; return Step::Next;
    case Op::Pop: --sp_; return Step::Next;
    case Op::Dup: pile_[sp_] = pile_[sp_ - 1]; ++sp_; return Step::Next;
    case Op::Dup2:
      pile_[sp_] = pile_[sp_ - 2];
      pile_[sp_ + 1] = pile_[sp_ - 1];
      sp_ += 2;
      return Step::Next;
    case Op::Insert: {
      // … x1 … xn v -> … v x1 … xn
      const uint32_t n = ch->code[ip + 1];
      const Value v = pile_[sp_ - 1];
      for (uint32_t i = sp_ - 1; i > sp_ - 1 - n; --i) pile_[i] = pile_[i - 1];
      pile_[sp_ - 1 - n] = v;
      return Step::Next;
    }
    case Op::GetName:
    case Op::GetNameCall:
    case Op::TypeofName: return op_nom(op, nom());
    case Op::SetName: return op_set_name(nom());
    case Op::DeleteName: {
      Str* x = nom();
      bool r = true;
      for (Env* e = f.env; e != nullptr; e = e->parent()) {
        Obj* o = e->object();
        if (e->env_kind() == EnvKind::Declarative) {
          if (o->find_own(x) == nullptr) continue;
          // Liaison déclarative : NON configurable (§5.4) -- `delete` rend faux
          // et elle survit ; SAUF la `var` posée par un eval (§10.5 étape 2),
          // configurable : supprimée, vrai.
          r = o->remove_own(x);
          break;
        }
        const Trouve t = trouver(o, x, true);
        if (!t.present) continue;
        if (t.porteur == o) {
          const int s = supprimer(o, x);
          if (s < 0) return echec_suppression(s);
          r = s == 1;
        }
        break;
      }
      pile_[sp_++] = Value::boolean(r);
      return Step::Next;
    }
    case Op::DeclLexical: {
      // Une liaison en ZONE MORTE dans le maillon courant : la lire ou
      // l'écrire avant InitLexical lève une ReferenceError. Le maillon
      // lexical du programme a été vérifié À L'ENTRÉE (verifier_couche_lexicale) ;
      // ailleurs (un bloc, un corps de fonction, un eval), une liaison déjà
      // présente est une redéclaration.
      Str* x = nom();
      const bool constante = ch->code[ip + 5] != 0;
      Obj* o = f.env->object();
      if (o->find_own(x) != nullptr)
        return lever(ErrorKind::SyntaxError, u"`" + std::u16string(x->view()) + u"` est déjà déclaré");
      if (!o->add_own(heap_, x, Value(), static_cast<uint8_t>(kUninit | (constante ? kConst : kWritable))))
        return refus_du_tas();
      return Step::Next;
    }
    case Op::InitLexical: {
      // v -> : initialise la liaison du maillon COURANT (le compilateur émet
      // l'InitLexical dans le maillon même de son DeclLexical).
      Property* p = f.env->object()->find_own(nom());
      assert(p != nullptr);
      if (p == nullptr) return lever(ErrorKind::SyntaxError, u"liaison lexicale introuvable (défaut interne)");
      Heap::note_write(f.env->object());
      p->value = pile_[--sp_];
      p->flags = static_cast<uint8_t>(p->flags & ~kUninit);
      return Step::Next;
    }
    case Op::PushWith: {
      // o -> : un maillon de nature OBJET au-dessus du courant (§5.4).
      const Value o = pile_[sp_ - 1];
      if (o.is_nullish()) return lever(ErrorKind::TypeError, u"`with` sur " + decrire(o));
      // ToObject (ES5.1 §12.10 étape 2) : une primitive est ENVELOPPÉE. Un
      // refus du tas tombe avant tout effet : rejouable.
      Obj* cible = nullptr;
      if (o.is_object()) {
        cible = o.as_obj();
      } else {
        cible = envelopper(o);
        if (cible == nullptr) return refus_du_tas();
      }
      Env* e = heap_.new_env(EnvKind::With, cible, f.env);
      if (e == nullptr) return refus_du_tas();
      f.env = e;
      --sp_;
      return Step::Next;
    }
    case Op::CallEval: {
      // f this a1…an -> r. L'appelé EST l'eval intrinsèque : eval DIRECT. Tout
      // autre appelé (un `eval` redéfini par le script) : un appel ordinaire.
      const uint32_t argc = ch->code[ip + 1];
      const uint32_t base = sp_ - argc - 2;
      const Value fn = pile_[base];
      if (!(est_fonction(fn) && fn.as_obj() == intr_.eval)) return op_appel(Op::Call, argc);
      return entrer_eval(base + 2, argc, true, RetourVers::Pile, base);
    }
    case Op::TryBegin:
      // -> : ouvre un gestionnaire ; la cible reçoit l'exception sur une pile
      // ramenée à son niveau d'ICI, dans le maillon d'ICI.
      gestionnaires_.push_back(Gestionnaire{static_cast<uint32_t>(trames_.size() - 1), sp_, u32(), f.env});
      return Step::Next;
    case Op::TryEnd:
      // -> : le try se ferme sans exception (fin, ou saut sortant qui le
      // traverse) : son gestionnaire, le plus récent, est celui de CETTE trame.
      assert(!gestionnaires_.empty() && gestionnaires_.back().trame == trames_.size() - 1);
      if (gestionnaires_.empty() || gestionnaires_.back().trame != trames_.size() - 1)
        return lever(ErrorKind::SyntaxError, u"TryEnd sans TryBegin (défaut interne du compilateur)");
      gestionnaires_.pop_back();
      return Step::Next;
    case Op::PushCatchScope: {
      // e -> : un maillon déclaratif qui lie le paramètre du catch (ES5.1
      // §12.14) ; liaison inscriptible, non configurable comme toute liaison
      // déclarative (delete rend faux).
      Env* e = heap_.new_env(EnvKind::Declarative, nullptr, f.env);
      if (e == nullptr || !e->object()->add_own(heap_, nom(), pile_[sp_ - 1], kWritable | kEnumerable))
        return refus_du_tas();
      f.env = e;
      --sp_;
      return Step::Next;
    }
    case Op::GetProp: {
      if (f.etape == 1) {   // retour de l'accesseur
        pile_[sp_ - 1] = f.recu;
        f.recu = Value();
        return Step::Next;
      }
      Value out;
      const Step st = lire(pile_[sp_ - 1], nom(), 1, out);
      if (st != Step::Next) return st;
      pile_[sp_ - 1] = out;
      return Step::Next;
    }
    case Op::SetProp: {
      // o v -> v
      if (f.etape == 1) {   // retour du mutateur
        f.recu = Value();
      } else {
        const Value o = pile_[sp_ - 2];
        Str* x = nom();
        if (o.is_nullish())
          return lever(ErrorKind::TypeError, u"impossible d'écrire " + std::u16string(x->view()) + u" sur " +
                                                 decrire(o));
        const Step st = o.is_object() ? ecrire(o.as_obj(), x, sp_ - 1, o, 1) : ecrire_sur_primitive(o, x, sp_ - 1, 1);
        if (st != Step::Next) return st;
      }
      pile_[sp_ - 2] = pile_[sp_ - 1];
      --sp_;
      return Step::Next;
    }
    case Op::GetElem:
    case Op::SetElem:
    case Op::DeleteElem: return op_elem(op);
    case Op::DeleteProp: {
      const Value o = pile_[sp_ - 1];
      Str* x = nom();
      if (o.is_nullish())
        return lever(ErrorKind::TypeError, u"impossible de supprimer " + std::u16string(x->view()) + u" de " +
                                               decrire(o));
      bool r = true;
      if (o.is_object()) {
        const int s = supprimer(o.as_obj(), x);
        if (s < 0) return echec_suppression(s);
        r = s == 1;
      }
      pile_[sp_ - 1] = Value::boolean(r);
      return Step::Next;
    }
    case Op::In: {
      // k o -> b. ⚠️ L'opérande GAUCHE est converti (§9.4) -- APRÈS le refus
      // d'un opérande droit qui n'est pas un objet (ES5.1 §11.8.7).
      const Value o = pile_[sp_ - 1];
      if (!o.is_object()) return lever(ErrorKind::TypeError, u"`in` exige un objet à droite, pas " + decrire(o));
      const Step st = to_primitive(sp_ - 2, true);
      if (st != Step::Next) return st;
      Str* cle = en_chaine(pile_[sp_ - 2]);
      if (cle == nullptr) return refus_du_tas();
      pile_[sp_ - 2] = Value::boolean(trouver(o.as_obj(), cle, true).present);
      --sp_;
      return Step::Next;
    }
    case Op::InstanceOf: {
      // v F -> b. F.prototype est NON configurable sur toute fonction : jamais un accesseur (§9.4).
      const Value fn = pile_[sp_ - 1], v = pile_[sp_ - 2];
      if (!est_fonction(fn)) return lever(ErrorKind::TypeError, u"`instanceof` exige une fonction à droite");
      // Une Bound interroge sa CIBLE (ES5.1 §15.3.4.5.3) -- jamais une Bound : aplatie.
      Fun* cible = static_cast<Fun*>(fn.as_obj());
      if (cible->form() == FunForm::Bound) cible = cible->bound_target();
      bool r = false;
      if (v.is_object()) {
        const Trouve t = trouver(cible, atomes_[kPrototype], false);
        if (!t.present || (t.prop != nullptr && (t.prop->flags & kAccessor)) || !t.valeur.is_object())
          return lever(ErrorKind::TypeError, u"le `prototype` de la fonction n'est pas un objet");
        for (Obj* x = v.as_obj()->prototype(); x != nullptr; x = x->prototype())
          if (x == t.valeur.as_obj()) {
            r = true;
            break;
          }
      }
      pile_[sp_ - 2] = Value::boolean(r);
      --sp_;
      return Step::Next;
    }
    case Op::Add:
    case Op::Sub:
    case Op::Mul:
    case Op::Div:
    case Op::Mod:
    case Op::Shl:
    case Op::Shr:
    case Op::Ushr:
    case Op::BitAnd:
    case Op::BitOr:
    case Op::BitXor:
    case Op::Lt:
    case Op::Gt:
    case Op::Le:
    case Op::Ge: return op_binaire(op);
    case Op::Neg:
    case Op::ToNumber:
    case Op::BitNot: {
      const Step st = to_primitive(sp_ - 1, false);
      if (st != Step::Next) return st;
      const double d = primitive_en_nombre(pile_[sp_ - 1]);
      pile_[sp_ - 1] = Value::number(op == Op::Neg ? -d : op == Op::BitNot ? static_cast<double>(~to_int32(d)) : d);
      return Step::Next;
    }
    case Op::Not: pile_[sp_ - 1] = Value::boolean(!to_boolean(pile_[sp_ - 1])); return Step::Next;
    case Op::Typeof: pile_[sp_ - 1] = typeof_de(pile_[sp_ - 1]); return Step::Next;
    case Op::Inc:
    case Op::Dec: {
      // Sur un nombre DÉJÀ converti (le compilateur émet ToNumber avant).
      const double d = primitive_en_nombre(pile_[sp_ - 1]);
      pile_[sp_ - 1] = Value::number(op == Op::Inc ? d + 1 : d - 1);
      return Step::Next;
    }
    case Op::ToStringOp: {
      const Step st = to_primitive(sp_ - 1, true);
      if (st != Step::Next) return st;
      Str* s = en_chaine(pile_[sp_ - 1]);
      if (s == nullptr) return refus_du_tas();
      pile_[sp_ - 1] = Value::string(s);
      return Step::Next;
    }
    case Op::Eq: return op_egal(false);
    case Op::Ne: return op_egal(true);
    case Op::StrictEq:
    case Op::StrictNe: {
      const bool r = strict_equals(pile_[sp_ - 2], pile_[sp_ - 1]);
      pile_[sp_ - 2] = Value::boolean(op == Op::StrictEq ? r : !r);
      --sp_;
      return Step::Next;
    }
    case Op::Jump: f.pc = u32(); return Step::Next;
    case Op::JumpIfFalse:
      if (!to_boolean(pile_[--sp_])) f.pc = u32();
      return Step::Next;
    case Op::JumpIfTrue:
      if (to_boolean(pile_[--sp_])) f.pc = u32();
      return Step::Next;
    case Op::JumpIfFalseKeep:   // v -> v (saut) ou -> (suite)
      if (!to_boolean(pile_[sp_ - 1])) f.pc = u32();
      else --sp_;
      return Step::Next;
    case Op::JumpIfTrueKeep:
      if (to_boolean(pile_[sp_ - 1])) f.pc = u32();
      else --sp_;
      return Step::Next;
    case Op::Call:
    case Op::New: return op_appel(op, ch->code[ip + 1]);
    case Op::Return: return op_return();
    case Op::Tremplin: {
      // this a1…an -> r, DANS la trame tremplin (pousser_tremplin) : ses opérandes
      // SONT des cases de son instruction -- tout s'y fait en place (conversions
      // reprenables, Pushed, Retry, Interrupted) ; la trame rend par `Return`.
      // ⚠️ Un `new` déplié (`new (F.bind(…))(o)`) : la trame porte Construit, et
      // l'appel aussi -- sans receveur, sinon le [[Construct]] se perdrait en [[Call]].
      const Frame& t = trames_.back();
      const uint32_t b = t.base_pile;
      if (t.retour == RetourVers::Construit)
        return appeler(t.callee, Value(), b + 1, sp_ - b - 1, RetourVers::Construit, b);
      return appeler(t.callee, pile_[b], b + 1, sp_ - b - 1, RetourVers::Pile, b);
    }
    case Op::CallIntrinsic: {
      // a1…an -> r (§12.4). Le receveur est undefined HORS PILE ; ⚠️ `true` comme
      // operandes_en_place est PORTEUR : les arguments SONT des cases de
      // l'instruction, convertis EN PLACE -- `%ToString(objet)` y tourne le
      // toString de l'utilisateur par trame, reprenable.
      const uint32_t id = u32();
      const uint32_t argc = ch->code[ip + 5];
      assert(id < kNativeCount && intrinseques_amorce_[id] != nullptr);
      const uint32_t base = sp_ - argc;
      return appeler_natif(intrinseques_amorce_[id], Value(), kHorsPile, base, argc, /*operandes_en_place*/ true,
                           RetourVers::Pile, base);
    }
    case Op::Throw:
      // v -> : l'exception en vol ; dispatch() cherche son gestionnaire.
      exception_ = pile_[--sp_];
      return Step::Threw;
    case Op::This: pile_[sp_++] = f.this_v; return Step::Next;
    case Op::NewObject: {
      PlainObj* o = heap_.new_object(intr_.object_proto);
      if (o == nullptr) return refus_du_tas();
      pile_[sp_++] = Value::object(o);
      return Step::Next;
    }
    case Op::NewRegex: {
      // Un objet NEUF à chaque évaluation (ES5.1 §7.8.5), qui EMPRUNTE le
      // programme compilé avec le script. nullptr : rien de visible n'a eu lieu
      // (regexp_instancier alloue tout avant d'écrire) -- rejouable.
      Regex* r = regexp_instancier(*this, intr_.regexp_proto, nullptr, f.chunk, u32());
      if (r == nullptr) return refus_du_tas();
      pile_[sp_++] = Value::object(r);
      return Step::Next;
    }
    case Op::NewArray: {
      Arr* a = heap_.new_array(intr_.array_proto);
      if (a == nullptr) return refus_du_tas();
      pile_[sp_++] = Value::object(a);
      return Step::Next;
    }
    case Op::InitElem: {
      Arr* a = static_cast<Arr*>(pile_[sp_ - 2].as_obj());
      if (!a->put_index(heap_, u32(), pile_[sp_ - 1])) return refus_du_tas();
      --sp_;
      return Step::Next;
    }
    case Op::SetArrayLength: {
      Arr* a = static_cast<Arr*>(pile_[sp_ - 1].as_obj());
      const bool entier = a->set_length(heap_, u32());   // un littéral n'a aucun indice non configurable
      assert(entier);
      (void)entier;
      return Step::Next;
    }
    case Op::InitProp: {
      // o v -> o : définition PROPRE, qui ignore les accesseurs hérités.
      Obj* o = pile_[sp_ - 2].as_obj();
      Str* x = nom();
      if (Property* p = o->find_own(x)) {
        Heap::note_write(o);
        p->value = pile_[sp_ - 1];
        p->getter = p->setter = Value();
        p->flags = kDefaultData;
      } else if (!o->add_own(heap_, x, pile_[sp_ - 1], kDefaultData)) {
        return refus_du_tas();
      }
      --sp_;
      return Step::Next;
    }
    case Op::InitGetter:
    case Op::InitSetter: {
      // o f -> o
      Obj* o = pile_[sp_ - 2].as_obj();
      Str* x = nom();
      const Value fn = pile_[sp_ - 1];
      const bool get = op == Op::InitGetter;
      if (Property* p = o->find_own(x)) {
        Heap::note_write(o);
        if (!(p->flags & kAccessor)) {
          p->value = p->getter = p->setter = Value();
          p->flags = kEnumerable | kConfigurable | kAccessor;
        }
        (get ? p->getter : p->setter) = fn;
      } else if (!o->add_accessor(heap_, x, get ? fn : Value(), get ? Value() : fn, kEnumerable | kConfigurable)) {
        return refus_du_tas();
      }
      --sp_;
      return Step::Next;
    }
    case Op::Closure: {
      Fun* fn = creer_fonction(f.chunk, u32(), f.env, f.this_v);
      if (fn == nullptr) return refus_du_tas();
      pile_[sp_++] = Value::function(fn);
      return Step::Next;
    }
    case Op::PushBlockScope: {
      Env* e = heap_.new_env(EnvKind::Declarative, nullptr, f.env);
      if (e == nullptr) return refus_du_tas();
      f.env = e;
      return Step::Next;
    }
    case Op::PopScope: f.env = f.env->parent(); return Step::Next;
    case Op::ForInPrepare: return op_for_in_prepare();
    case Op::ForInNext: return op_for_in_next(u32());
    case Op::SetCompletion: f.completion = pile_[--sp_]; return Step::Next;
    case Op::RenewBlockScope: {
      // LA LIAISON PAR ITÉRATION de `for (let i…)` : le maillon courant est
      // REMPLACÉ par une copie (mêmes noms, valeurs, attributs ; même parent).
      // Une fermeture créée au tour précédent garde l'ancien maillon.
      Env* ancien = f.env;
      assert(ancien->env_kind() == EnvKind::Declarative);
      Env* neuf = heap_.new_env(EnvKind::Declarative, nullptr, ancien->parent());
      if (neuf == nullptr) return refus_du_tas();
      const Obj* src = ancien->object();
      for (size_t i = 0; i < src->own_count(); ++i) {
        const Property& p = src->own_at(i);
        if (!neuf->object()->add_own(heap_, p.key, p.value, p.flags)) return refus_du_tas();
      }
      f.env = neuf;
      return Step::Next;
    }
    case Op::End:
      // La trame d'un EVAL rend sa complétion comme un Return la sienne.
      if (f.retour != RetourVers::Fin) return rendre(f.completion);
      resultat_ = f.completion;
      trames_.pop_back();   // `f` pend désormais
      sp_ = 0;
      gestionnaires_.clear();
      return Step::Returned;
    case Op::kCount: break;
  }
  assert(false && "opcode hors table");
  return lever(ErrorKind::SyntaxError, u"opcode inconnu (défaut interne de la machine)");
}

}  // namespace sshos::web::js
