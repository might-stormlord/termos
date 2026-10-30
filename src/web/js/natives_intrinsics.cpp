// src/web/js/natives_intrinsics.cpp -- LES INTRINSÈQUES DE L'AMORCE (§12.4) :
// les `%Nom(…)` que le compilateur d'amorce résout par leur nom (porteur
// Intrinseque, native.hpp) et que Op::CallIntrinsic appelle avec un receveur
// undefined. Posées NULLE PART : aucun script d'utilisateur ne les atteint.
// ⚠️ Comme tout natif, aucune n'appelle de JavaScript (§9.5) : leurs arguments
// arrivent convertis par le répartiteur, EN PLACE.
// ⚠️ ALLOUER D'ABORD, ÉCRIRE ENSUITE (R6) : chaque intrinsèque qui écrit sur un
// objet préexistant interne ses noms et RÉSERVE ses places avant la première
// écriture -- un refus du tas se rejoue (rejouable = vrai).
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <string>

#include "web/js/native.hpp"
#include "web/js/vm.hpp"

namespace sshos::web::js {

namespace {

Value arg(const Value* argv, size_t argc, size_t i) { return i < argc ? argv[i] : Value(); }

// UNE AMORCE MAL ÉCRITE (un type d'argument faux) : nommée, jamais un plantage.
Completion defaut(Vm& vm, std::u16string_view quoi) {
  return native_throw(vm, ErrorKind::TypeError, u"défaut de l'amorce : " + std::u16string(quoi));
}

bool est_fonction(const Value& v) { return v.js_type() == Type::Function; }

// Une clé d'indice de tableau (ES5.1 §15.4) : décimale canonique, < 2^32 - 1.
[[maybe_unused]] bool est_un_indice(std::u16string_view k) {
  if (k.empty() || k.size() > 10 || (k.size() > 1 && k[0] == u'0')) return false;
  uint64_t v = 0;
  for (char16_t c : k) {
    if (c < u'0' || c > u'9') return false;
    v = v * 10 + static_cast<uint64_t>(c - u'0');
  }
  return v < 4294967295ull;
}

// Un genre d'erreur (l'ordre d'ErrorKind, vm.hpp) : un entier dans [0, kCount).
bool genre_valide(const Value& v, size_t& out) {
  if (!v.is_number()) return false;
  const double d = v.as_number();
  if (!(d >= 0 && d < static_cast<double>(ErrorKind::kCount)) || d != std::floor(d)) return false;
  out = static_cast<size_t>(d);
  return true;
}

// LA LONGUEUR d'une fonction de l'amorce : sa propriété `length` EXISTE (posée
// par creer_fonction, ni inscriptible ni configurable, §12.9) -- écrite par
// set_own_value, l'écriture INTERNE qui ignore `writable`.
Property* longueur_de(Vm& vm, Fun* f) {
  Property* p = f->find_own(vm.atome(Vm::kLength));
  return (p != nullptr && !(p->flags & kAccessor)) ? p : nullptr;
}

// Pose `v` sous `nom` sur `o` : la propriété existante est réécrite, sinon
// ajoutée. PRÉCONDITION : la place est réservée (reserve_own) si elle manque.
bool poser(Heap& h, Obj* o, Str* nom, Value v, uint8_t drapeaux) {
  if (Property* p = o->find_own(nom)) {
    o->set_own_attributes(p, drapeaux, v, Value(), Value());
    return true;
  }
  return o->add_own(h, nom, v, drapeaux);
}

// RÉSERVER la place de `nom` sur `o` s'il ne l'a pas : vrai si la pose suivante
// ne peut plus manquer de tas.
bool reserver(Heap& h, Obj* o, const Str* nom) { return o->find_own(nom) != nullptr || o->reserve_own(h, 1); }

}  // namespace

// %Install(porteur, nom, f, longueur) : `porteur` est le nom d'amorce d'un
// Porteur (kNomsDePorteurs) ; `f` y est posée sous `nom` (inscriptible,
// configurable, non énumérable : ES5.1 §15, introduction), puis sa `length` fixée.
Completion intr_install(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value p = arg(argv, argc, 0), n = arg(argv, argc, 1), f = arg(argv, argc, 2), l = arg(argv, argc, 3);
  if (!p.is_string() || !n.is_string() || !est_fonction(f) || !l.is_number())
    return defaut(vm, u"%Install(porteur, nom, fonction, longueur)");
  Obj* porteur = nullptr;
  for (size_t i = 0; i < kPorteurCount; ++i) {
    const std::u16string_view a = kNomsDePorteurs[i].amorce;
    if (!a.empty() && a == p.as_str()->view()) porteur = vm.porteur_for_natives(static_cast<Porteur>(i));
  }
  if (porteur == nullptr) return defaut(vm, u"%Install : porteur inconnu ou absent");
  Fun* fn = static_cast<Fun*>(f.as_obj());
  Property* lp = longueur_de(vm, fn);
  if (lp == nullptr) return defaut(vm, u"%Install : fonction sans `length`");
  Heap& h = vm.heap();
  Str* nom = h.intern(n.as_str()->view());
  if (nom == nullptr || !reserver(h, porteur, nom)) return native_heap_refusal();
  // ÉCRIRE ENSUITE : plus rien ne manque de tas.
  if (!poser(h, porteur, nom, f, kWritable | kConfigurable)) return defaut(vm, u"%Install : pose refusée");
  fn->set_own_value(lp, l);
  return native_value(Value::undefined());
}

// %InstallCtor(nom, f, genre, longueur) : un constructeur d'erreur (ES5.1
// §15.11.3, §15.11.7) -- `global[nom] = f` (inscriptible, configurable),
// `f.prototype = error_proto[genre]` (drapeaux 0, §15.11.3.1),
// `error_proto[genre].constructor = f` (§15.11.4.1), sa `length`, et [[Construct]].
Completion intr_install_ctor(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value n = arg(argv, argc, 0), f = arg(argv, argc, 1), g = arg(argv, argc, 2), l = arg(argv, argc, 3);
  size_t genre = 0;
  if (!n.is_string() || !est_fonction(f) || !genre_valide(g, genre) || !l.is_number())
    return defaut(vm, u"%InstallCtor(nom, fonction, genre, longueur)");
  Fun* fn = static_cast<Fun*>(f.as_obj());
  Property* lp = longueur_de(vm, fn);
  if (lp == nullptr) return defaut(vm, u"%InstallCtor : fonction sans `length`");
  Heap& h = vm.heap();
  Obj* global = vm.global();
  Obj* proto = vm.intrinsics().error_proto[genre];
  Str* nom = h.intern(n.as_str()->view());
  if (nom == nullptr || !reserver(h, global, nom) || !reserver(h, fn, vm.atome(Vm::kPrototype)) ||
      !reserver(h, proto, vm.atome(Vm::kConstructor)))
    return native_heap_refusal();
  // ÉCRIRE ENSUITE.
  if (!poser(h, global, nom, f, kWritable | kConfigurable) ||
      !poser(h, fn, vm.atome(Vm::kPrototype), Value::object(proto), 0) ||
      !poser(h, proto, vm.atome(Vm::kConstructor), f, kWritable | kConfigurable))
    return defaut(vm, u"%InstallCtor : pose refusée");
  fn->set_own_value(lp, l);
  fn->mark_bootstrap_constructor();
  return native_value(Value::undefined());
}

// %ToString(x) : converti par le répartiteur ; `undefined` arrive tel quel (la
// règle de Coerce, native.hpp) et devient "undefined" (ES5.1 §9.8).
Completion intr_to_string(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value x = arg(argv, argc, 0);
  if (x.is_undefined()) return native_value(Value::string(vm.atome(Vm::kUndefined)));
  return native_value(x);
}

// %ToNumber(x) : `undefined` devient NaN (ES5.1 §9.3).
Completion intr_to_number(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value x = arg(argv, argc, 0);
  if (x.is_undefined()) return native_value(Value::number(std::nan("")));
  return native_value(x);
}

// %ToObject(x) : le répartiteur a enveloppé une primitive, levé pour null/undefined.
Completion intr_to_object(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return native_value(arg(argv, argc, 0));
}

// %ToUint32(x) (ES5.1 §9.6), après ToNumber.
Completion intr_to_uint32(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value x = arg(argv, argc, 0);
  const double d = x.is_undefined() ? std::nan("") : x.as_number();
  return native_value(Value::number(static_cast<double>(to_uint32(d))));
}

// %ToInteger(x) (ES5.1 §9.4), après ToNumber : NaN -> +0 ; sinon signe × floor(|x|).
Completion intr_to_integer(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value x = arg(argv, argc, 0);
  const double d = x.is_undefined() ? std::nan("") : x.as_number();
  if (std::isnan(d)) return native_value(Value::number(0));
  if (std::isinf(d) || d == 0) return native_value(Value::number(d));
  return native_value(Value::number(d < 0 ? -std::floor(-d) : std::floor(d)));
}

// %CheckCoercible(x) (ES5.1 §9.10) : null/undefined -> TypeError ; rend `x`.
Completion intr_check_coercible(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value x = arg(argv, argc, 0);
  if (x.is_nullish())
    return native_throw(vm, ErrorKind::TypeError,
                        std::u16string(x.is_null() ? u"null" : u"undefined") + u" ne peut pas être converti en objet");
  return native_value(x);
}

// %IsCallable(x) (ES5.1 §9.11) : sans lire aucune propriété.
Completion intr_is_callable(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return native_value(Value::boolean(est_fonction(arg(argv, argc, 0))));
}

namespace {
Completion lever_message(Vm& vm, ErrorKind k, const Value* argv, size_t argc) {
  const Value m = arg(argv, argc, 0);
  if (m.is_string()) return native_throw(vm, k, m.as_str()->view());
  return native_throw(vm, k, u"undefined");   // seul undefined échappe à ToString
}
}  // namespace

Completion intr_throw_type_error(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return lever_message(vm, ErrorKind::TypeError, argv, argc);
}

Completion intr_throw_range_error(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return lever_message(vm, ErrorKind::RangeError, argv, argc);
}

// %NewError(genre) : une Box Error de prototype error_proto[genre], SANS
// `message` propre (ES5.1 §15.11.1.1 : posé seulement si l'argument n'est pas
// undefined -- c'est l'amorce qui le pose, par %DefineData).
Completion intr_new_error(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  size_t genre = 0;
  if (!genre_valide(arg(argv, argc, 0), genre)) return defaut(vm, u"%NewError(genre)");
  Box* b = vm.heap().new_box(vm.intrinsics().error_proto[genre], Value(), BoxClass::Error);
  if (b == nullptr) return native_heap_refusal();
  return native_value(Value::object(b));
}

// %DefineData(o, nom, v, drapeaux) : pose ou écrase une propriété de DONNÉES
// PROPRE -- une écriture INTERNE, qui ignore `writable` (le `message` d'une erreur).
Completion intr_define_data(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value o = arg(argv, argc, 0), n = arg(argv, argc, 1), v = arg(argv, argc, 2), d = arg(argv, argc, 3);
  if (!(o.is_object() || est_fonction(o)) || !n.is_string() || !d.is_number() || d.as_number() < 0 ||
      d.as_number() > (kWritable | kEnumerable | kConfigurable) || d.as_number() != std::floor(d.as_number()))
    return defaut(vm, u"%DefineData(objet, nom, valeur, drapeaux)");
  Heap& h = vm.heap();
  Obj* cible = o.as_obj();
  // SON SEUL USAGE (12a) : `message` sur une Box d'erreur neuve. Ni l'extensibilité
  // ni la partie dense d'un Arr ne sont gérées : un appelant futur qui en aurait
  // besoin passe par le mutateur qui les connaît (12b, %DefineOwn).
  assert(cible->extensible() && "%DefineData sur un objet non extensible");
  assert(!est_un_indice(n.as_str()->view()) && "%DefineData sur une clé d'indice");
  Str* nom = h.intern(n.as_str()->view());
  if (nom == nullptr || !reserver(h, cible, nom)) return native_heap_refusal();
  if (!poser(h, cible, nom, v, static_cast<uint8_t>(d.as_number()))) return defaut(vm, u"%DefineData : pose refusée");
  return native_value(Value::undefined());
}

}  // namespace sshos::web::js
