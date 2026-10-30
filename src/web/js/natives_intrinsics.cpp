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
#include <algorithm>
#include <string>
#include <vector>

#include "web/js/native.hpp"
#include "web/js/number.hpp"
#include "web/js/vm.hpp"

namespace sshos::web::js {

namespace {

Value arg(const Value* argv, size_t argc, size_t i) { return i < argc ? argv[i] : Value(); }

// UNE AMORCE MAL ÉCRITE (un type d'argument faux) : nommée, jamais un plantage.
Completion defaut(Vm& vm, std::u16string_view quoi) {
  return native_throw(vm, ErrorKind::TypeError, u"défaut de l'amorce : " + std::u16string(quoi));
}

bool est_fonction(const Value& v) { return v.js_type() == Type::Function; }

// Une clé d'indice de tableau (ES5.1 §15.4) : décimale canonique, < 2^32 - 1 ;
// `out` reçoit sa valeur.
bool indice_de(std::u16string_view k, uint32_t& out) {
  if (k.empty() || k.size() > 10 || (k.size() > 1 && k[0] == u'0')) return false;
  uint64_t v = 0;
  for (char16_t c : k) {
    if (c < u'0' || c > u'9') return false;
    v = v * 10 + static_cast<uint64_t>(c - u'0');
  }
  if (v >= 4294967295ull) return false;
  out = static_cast<uint32_t>(v);
  return true;
}

[[maybe_unused]] bool est_un_indice(std::u16string_view k) {
  uint32_t i = 0;
  return indice_de(k, i);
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

// %InstallRegExp(f) (satellite R4b) : le constructeur RegExp (ES5.1 §15.10.3-.5)
// -- `global.RegExp = f` (inscriptible, configurable : §15, introduction),
// `f.prototype = RegExp.prototype` (drapeaux 0, §15.10.5.1),
// `RegExp.prototype.constructor = f` (inscriptible, configurable, §15.10.6.1), et
// [[Construct]]. Sa `length` vaut déjà 2 (deux paramètres, creer_fonction).
// ⚠️ ALLOUER D'ABORD : les trois places réservées avant la première pose.
Completion intr_install_regexp(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value f = arg(argv, argc, 0);
  if (!est_fonction(f)) return defaut(vm, u"%InstallRegExp(fonction)");
  Fun* fn = static_cast<Fun*>(f.as_obj());
  Heap& h = vm.heap();
  Obj* global = vm.global();
  Obj* proto = vm.intrinsics().regexp_proto;
  Str* nom = h.intern(u"RegExp");
  if (nom == nullptr || !reserver(h, global, nom) || !reserver(h, fn, vm.atome(Vm::kPrototype)) ||
      !reserver(h, proto, vm.atome(Vm::kConstructor)))
    return native_heap_refusal();
  // ÉCRIRE ENSUITE.
  if (!poser(h, global, nom, f, kWritable | kConfigurable) ||
      !poser(h, fn, vm.atome(Vm::kPrototype), Value::object(proto), 0) ||
      !poser(h, proto, vm.atome(Vm::kConstructor), f, kWritable | kConfigurable))
    return defaut(vm, u"%InstallRegExp : pose refusée");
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


// --- 12b : LES DESCRIPTEURS (ES5.1 §8.10, §8.12.9, §15.4.5.1, §10.6) -------------
//
// ⚠️ LE DESCRIPTEUR ARRIVE DÉJÀ LU, EN ENTIER (Review Focus n° 4) : l'amorce
// (lireDescripteur, builtins_boot.cpp) a fait ToPropertyDescriptor (§8.10.5) en
// JavaScript -- ses champs peuvent être des accesseurs. %DefineOwn ne lit AUCUNE
// propriété de l'utilisateur : il compare, alloue, puis écrit.

namespace {

// Les champs PRÉSENTS d'un descripteur (le masque `champs` de %DefineOwn).
enum Champ : uint32_t { kChValeur = 1, kChEcrivable = 2, kChGet = 4, kChSet = 8, kChEnumerable = 16, kChConfigurable = 32 };

struct Descripteur {
  uint32_t champs = 0;
  Value valeur, getter, setter;
  bool ecrivable = false, enumerable = false, configurable = false;
  // Le Throw de [[DefineOwnProperty]] (ronde 1 de 13, m2) : FAUX, un REJET (« Reject »
  // de §8.12.9 et §15.4.5.1) rend `false` sans lever ; toute autre erreur lève.
  bool jeter = true;
  [[nodiscard]] bool accesseur() const { return (champs & (kChGet | kChSet)) != 0; }   // IsAccessorDescriptor
  [[nodiscard]] bool donnees() const { return (champs & (kChValeur | kChEcrivable)) != 0; }   // IsDataDescriptor
};

// LA PROPRIÉTÉ PROPRE ACTUELLE ([[GetOwnProperty]]), VIRTUELLES COMPRISES : la
// partie dense et `length` d'un Arr, `length` et les indices d'une Box String
// (l'unité n'est PAS fabriquée : `unite` la porte, comparée sans allouer), la
// LIAISON d'un indice lié d'un `arguments` (sa valeur fait foi, §10.6).
struct Actuelle {
  bool presente = false;
  bool accesseur = false;
  Value valeur, getter, setter;
  bool ecrivable = false, enumerable = false, configurable = false;
  bool est_unite = false;   // une unité d'une Box String : `valeur` n'est pas fabriquée
  char16_t unite = 0;
  Property* prop = nullptr; // la propriété RÉELLE (nullptr : virtuelle ou absente)
  Property* liaison = nullptr;   // un indice LIÉ d'un `arguments`
};

const Str* chaine_virtuelle(const Obj* o) {
  if (o->cell_kind() != CellKind::Box) return nullptr;
  const Box* b = static_cast<const Box*>(o);
  return b->box_class() == BoxClass::String ? b->primitive_value().as_str() : nullptr;
}

Actuelle propre(Vm& vm, Obj* o, const Str* cle) {
  Actuelle c;
  uint32_t i = 0;
  const bool indice = indice_de(cle->view(), i);
  const bool longueur = same_text(cle, vm.atome(Vm::kLength));
  if (o->cell_kind() == CellKind::Arr) {
    Arr* a = static_cast<Arr*>(o);
    if (longueur) {
      c.presente = true;
      c.valeur = Value::number(a->length());
      c.ecrivable = a->length_writable();
      return c;
    }
    if (indice && i < a->dense().size()) {
      c.presente = c.ecrivable = c.enumerable = c.configurable = true;
      c.valeur = a->dense()[i];
      return c;
    }
  }
  if (const Str* s = chaine_virtuelle(o)) {
    if (longueur) {
      c.presente = true;
      c.valeur = Value::number(static_cast<double>(s->length()));
      return c;
    }
    if (indice && i < s->length()) {
      c.presente = c.enumerable = c.est_unite = true;
      c.unite = s->unit_at(i);
      return c;
    }
  }
  Property* p = o->find_own(cle);
  if (p == nullptr || (p->flags & kUninit)) return c;
  c.presente = true;
  c.prop = p;
  c.accesseur = (p->flags & kAccessor) != 0;
  c.enumerable = (p->flags & kEnumerable) != 0;
  c.configurable = (p->flags & kConfigurable) != 0;
  if (c.accesseur) {
    c.getter = p->getter;
    c.setter = p->setter;
  } else {
    c.ecrivable = (p->flags & kWritable) != 0;
    c.liaison = vm.liaison_liee_for_natives(o, cle);
    c.valeur = c.liaison != nullptr ? c.liaison->value : p->value;
  }
  return c;
}

// SameValue (§9.12) d'une valeur de descripteur et de la valeur ACTUELLE.
bool meme_valeur(const Value& v, const Actuelle& c) {
  if (c.est_unite) return v.is_string() && v.as_str()->length() == 1 && v.as_str()->unit_at(0) == c.unite;
  return same_value(v, c.valeur);
}

// §8.12.9 étape 6 : chaque champ présent du descripteur est déjà là, identique.
bool rien_ne_change(const Actuelle& c, const Descripteur& d) {
  if ((d.champs & kChEnumerable) && d.enumerable != c.enumerable) return false;
  if ((d.champs & kChConfigurable) && d.configurable != c.configurable) return false;
  if (d.donnees() && c.accesseur) return false;
  if (d.accesseur() && !c.accesseur) return false;
  if ((d.champs & kChValeur) && !meme_valeur(d.valeur, c)) return false;
  if ((d.champs & kChEcrivable) && d.ecrivable != c.ecrivable) return false;
  if ((d.champs & kChGet) && !same_value(d.getter, c.getter)) return false;
  if ((d.champs & kChSet) && !same_value(d.setter, c.setter)) return false;
  return true;
}

// LES REJETS DE §8.12.9 (étapes 3, 7, 9.a, 10.a, 11.a), SANS RIEN ÉCRIRE. Rendre
// Rien : étapes 5-6, aucune écriture (« return true »).
enum class Verdict : uint8_t { Ecrire, Rien, Rejet };
Verdict valider(const Actuelle& c, const Descripteur& d, bool extensible) {
  if (!c.presente) return extensible ? Verdict::Ecrire : Verdict::Rejet;                           // 3-4
  if (d.champs == 0 || rien_ne_change(c, d)) return Verdict::Rien;                                  // 5-6
  if (!c.configurable) {                                                                            // 7
    if ((d.champs & kChConfigurable) && d.configurable) return Verdict::Rejet;
    if ((d.champs & kChEnumerable) && d.enumerable != c.enumerable) return Verdict::Rejet;
  }
  if (!d.accesseur() && !d.donnees()) return Verdict::Ecrire;                                       // 8
  if (c.accesseur != d.accesseur()) return c.configurable ? Verdict::Ecrire : Verdict::Rejet;       // 9.a
  if (!c.accesseur) {                                                                               // 10.a
    if (!c.configurable && !c.ecrivable) {
      if ((d.champs & kChEcrivable) && d.ecrivable) return Verdict::Rejet;
      if ((d.champs & kChValeur) && !meme_valeur(d.valeur, c)) return Verdict::Rejet;
    }
    return Verdict::Ecrire;
  }
  if (!c.configurable) {                                                                            // 11.a
    if ((d.champs & kChSet) && !same_value(d.setter, c.setter)) return Verdict::Rejet;
    if ((d.champs & kChGet) && !same_value(d.getter, c.getter)) return Verdict::Rejet;
  }
  return Verdict::Ecrire;
}

// LA PROPRIÉTÉ APRÈS L'ÉCRITURE (étapes 4, 9.b-c et 12) : les attributs actuels,
// convertis si la forme change (Configurable et Enumerable gardés, le reste à
// ses défauts), puis chaque champ présent du descripteur.
struct Resultat {
  bool accesseur = false;
  Value valeur, getter, setter;
  uint8_t drapeaux = 0;
};
Resultat appliquer(const Actuelle& c, const Descripteur& d) {
  // La FORME : celle du descripteur s'il en a une (9.b-c : elle peut changer),
  // sinon l'actuelle (un descripteur générique, 8), sinon des données (4.a).
  // Les champs de l'AUTRE forme sont déjà à leurs défauts dans `c` -- propre() ne
  // remplit que ceux de la sienne : la conversion n'a rien à effacer.
  const bool accesseur = (d.accesseur() || d.donnees()) ? d.accesseur() : (c.presente && c.accesseur);
  Value valeur = c.valeur, getter = c.getter, setter = c.setter;
  bool ecrivable = c.ecrivable, enumerable = c.enumerable, configurable = c.configurable;
  if (d.champs & kChValeur) valeur = d.valeur;
  if (d.champs & kChEcrivable) ecrivable = d.ecrivable;
  if (d.champs & kChGet) getter = d.getter;
  if (d.champs & kChSet) setter = d.setter;
  if (d.champs & kChEnumerable) enumerable = d.enumerable;
  if (d.champs & kChConfigurable) configurable = d.configurable;
  Resultat r;
  r.accesseur = accesseur;
  r.drapeaux = static_cast<uint8_t>((enumerable ? kEnumerable : 0) | (configurable ? kConfigurable : 0));
  if (accesseur) {
    r.getter = getter;
    r.setter = setter;
    r.drapeaux = static_cast<uint8_t>(r.drapeaux | kAccessor);
  } else {
    r.valeur = valeur;
    if (ecrivable) r.drapeaux = static_cast<uint8_t>(r.drapeaux | kWritable);
  }
  return r;
}

// LE REJET : une TypeError nommée si Throw est vrai, sinon `false` (aucune allocation).
Completion rejet(Vm& vm, const Str* cle, std::u16string_view pourquoi, bool jeter) {
  if (!jeter) return native_value(Value::boolean(false));
  return native_throw(vm, ErrorKind::TypeError,
                      u"Object.defineProperty : `" + std::u16string(cle->view()) + u"` " + std::u16string(pourquoi));
}

Completion rejet_selon(Vm& vm, const Actuelle& c, const Str* cle, bool jeter) {
  return rejet(vm, cle, c.presente ? u"ne peut pas être redéfinie ainsi (non configurable)"
                                   : u"ne peut pas être ajoutée : l'objet n'est pas extensible", jeter);
}

// ÉCRIRE LE RÉSULTAT -- ALLOUER D'ABORD (R6) : la place d'une propriété neuve,
// puis l'écriture, qui ne peut plus manquer de tas. `c.prop` nul et `c.presente`
// faux : une propriété neuve, sous la clé `cle` (celle de l'appelant, jamais
// internée : une clé calculée, §7.1). Normal (undefined), ou le refus.
Completion poser_resultat(Vm& vm, Obj* o, Str* cle, const Actuelle& c, const Resultat& r) {
  Heap& h = vm.heap();
  if (c.prop != nullptr) {
    o->set_own_attributes(c.prop, r.drapeaux, r.valeur, r.getter, r.setter);
    return native_value(Value::undefined());
  }
  assert(!c.presente && "une propriété virtuelle passe par son propre chemin");
  if (o->own_count() >= Obj::kMaxOwnProperties)
    return native_throw(vm, ErrorKind::RangeError, u"trop de propriétés sur un objet");
  if (!o->reserve_own(h, 1)) return native_heap_refusal();
  // ÉCRIRE ENSUITE : la place est réservée, l'objet extensible (valider), sous le plafond.
  const bool ok = r.accesseur ? o->add_accessor(h, cle, r.getter, r.setter, r.drapeaux)
                              : o->add_own(h, cle, r.valeur, r.drapeaux);
  assert(ok);
  (void)ok;
  return native_value(Value::undefined());
}

// LA RÈGLE GÉNÉRALE (§8.12.9) sur un objet ordinaire, une fonction, une Box, un
// `arguments` -- et, pour ce dernier, §10.6 [[DefineOwnProperty]] étapes 4-5 :
// un accesseur DÉLIE l'indice ; une `value` écrit la LIAISON ; `writable: false`
// délie APRÈS (la propriété a reçu la valeur de la liaison : `appliquer` part de
// la valeur actuelle, qui EST celle de la liaison -- le correctif d'ES2015 au
// texte d'ES5.1, comme le gel de 11c).
Completion definir_ordinaire(Vm& vm, Obj* o, Str* cle, const Descripteur& d) {
  const Actuelle c = propre(vm, o, cle);
  const Verdict v = valider(c, d, o->extensible());
  if (v == Verdict::Rejet) return rejet_selon(vm, c, cle, d.jeter);
  if (v == Verdict::Ecrire) {
    // Une virtuelle d'une Box String n'est ni configurable ni inscriptible : tout
    // descripteur accepté y est sans effet (étape 6) -- jamais Ecrire.
    assert((c.prop != nullptr || !c.presente) && "une virtuelle d'une Box String réécrite");
    const Completion e = poser_resultat(vm, o, cle, c, appliquer(c, d));
    if (e.kind != Completion::Kind::Normal) return e;
  }
  if (c.liaison != nullptr) {
    Args* a = static_cast<Args*>(o);
    if (d.accesseur()) {
      a->unmap_key(cle);
    } else {
      if (d.champs & kChValeur) a->env()->object()->set_own_value(c.liaison, d.valeur);
      if ((d.champs & kChEcrivable) && !d.ecrivable) a->unmap_key(cle);
    }
  }
  return native_value(Value::undefined());
}

// ToNumber d'une PRIMITIVE (ES5.1 §9.3) : la `value` d'une `length`.
double en_nombre(const Value& v) {
  switch (v.js_type()) {
    case Type::Undefined: return std::nan("");
    case Type::Null: return 0;
    case Type::Bool: return v.as_bool() ? 1 : 0;
    case Type::Number: return v.as_number();
    case Type::String: return texte_en_nombre(v.as_str()->view());
    case Type::Object:
    case Type::Function: break;
  }
  return std::nan("");
}

// LE [[DefineOwnProperty]] DES TABLEAUX (ES5.1 §15.4.5.1).
Completion definir_dans_tableau(Vm& vm, Arr* a, Str* cle, const Descripteur& d) {
  Heap& h = vm.heap();
  const uint32_t ancienne = a->length();
  const bool longueur_ecrivable = a->length_writable();
  uint32_t i = 0;
  if (same_text(cle, vm.atome(Vm::kLength))) {
    const Actuelle c = propre(vm, a, cle);
    Descripteur nd = d;
    uint32_t n = ancienne;
    if (d.champs & kChValeur) {
      // Étapes 3.c-d. ⚠️ UNE `value` OBJET n'est pas convertie (ToNumber
      // appellerait du JavaScript, §9.5) : refusée nommément, comme `a.length = o`
      // dans Vm::ecrire.
      const double x = d.valeur.is_object() ? std::nan("") : en_nombre(d.valeur);
      n = to_uint32(x);
      if (static_cast<double>(n) != x) return native_throw(vm, ErrorKind::RangeError, u"longueur de tableau invalide");
      nd.valeur = Value::number(n);
    }
    // Étapes 3.g-j : une troncature d'une `length` non inscriptible est rejetée --
    // valider() le fait (10.a.ii : la valeur change) ; `writable: false` en même
    // temps qu'une troncature est DIFFÉRÉ après les suppressions (3.h-i, 3.m) --
    // le valider vrai ou faux revient au même (10.a ne regarde qu'une `length`
    // déjà non inscriptible), seul l'ORDRE des écritures compte, ci-dessous.
    const bool tronque = (d.champs & kChValeur) && n < ancienne;
    const bool fige = (d.champs & kChEcrivable) && !d.ecrivable;
    const Verdict v = valider(c, nd, a->extensible());
    if (v == Verdict::Rejet) return rejet_selon(vm, c, cle, d.jeter);
    if (v == Verdict::Rien) return native_value(Value::undefined());
    // Étape 3.l : la troncature s'ARRÊTE au premier indice non configurable
    // (Arr::set_length) -- un rejet APRÈS l'écriture. L'erreur se fabrique donc
    // AVANT (R6 : native_throw alloue, et un refus après une écriture serait rejoué).
    bool arretee = false;
    if (tronque) {
      for (size_t j = 0; j < a->own_count() && !arretee; ++j) {
        const Property& p = a->own_at(j);
        uint32_t k = 0;
        arretee = indice_de(p.key->view(), k) && k >= n && !(p.flags & kConfigurable);
      }
    }
    Value erreur;
    if (arretee && d.jeter) {
      erreur = vm.make_error(ErrorKind::TypeError, u"Object.defineProperty : la troncature de `length` bute sur un indice non configurable");
      if (erreur.is_undefined()) return native_heap_refusal();
    }
    // ÉCRIRE ENSUITE.
    if (n != ancienne) (void)a->set_length(h, n);   // faux : arrêtée -- `arretee` l'a prévu
    if (fige && longueur_ecrivable) a->make_length_readonly();
    if (arretee) return d.jeter ? Completion{Completion::Kind::Throw, erreur, AbortCause::None}
                                : native_value(Value::boolean(false));   // le rejet de 3.l, Throw faux
    return native_value(Value::undefined());
  }
  if (indice_de(cle->view(), i)) {
    if (i >= ancienne && !longueur_ecrivable)                                                       // 4.b
      return rejet(vm, cle, u"ne peut pas être ajoutée au-delà d'une `length` non inscriptible", d.jeter);
    const Actuelle c = propre(vm, a, cle);
    const Verdict v = valider(c, d, a->extensible());
    if (v == Verdict::Rejet) return rejet_selon(vm, c, cle, d.jeter);
    if (v == Verdict::Rien) return native_value(Value::undefined());
    if (i < a->dense().size()) {
      // UNE CASE DENSE dont le RÉSULTAT reste une donnée ordinaire {W, E, C} (m3,
      // revue de 12b : `defineProperty(a, i, {value: x})`) : la valeur s'écrit en
      // place, la case reste dense -- put_index sous dense().size() n'alloue pas.
      const Resultat ordinaire = appliquer(c, d);
      if (!ordinaire.accesseur && ordinaire.drapeaux == kDefaultData) {
        const bool ok = a->put_index(h, i, ordinaire.valeur);
        assert(ok);
        (void)ok;
        return native_value(Value::undefined());
      }
      // SINON elle devient une propriété ordinaire -- et toute la queue avec elle
      // (despecialiser : SANS trou ; ses clés et ses réserves AVANT la première
      // copie, le tableau INTACT sur un refus). La propriété est alors réelle et
      // configurable : la règle générale l'écrit sans allouer.
      if (!a->despecialiser(h, i)) return native_heap_refusal();
      const Actuelle reelle = propre(vm, a, cle);
      assert(reelle.prop != nullptr);
      const Resultat r = appliquer(reelle, d);
      a->set_own_attributes(reelle.prop, r.drapeaux, r.valeur, r.getter, r.setter);
      return native_value(Value::undefined());
    }
    const Completion e = poser_resultat(vm, a, cle, c, appliquer(c, d));
    if (e.kind != Completion::Kind::Normal) return e;
    if (i >= ancienne) (void)a->set_length(h, i + 1);                                               // 4.e
    return native_value(Value::undefined());
  }
  return definir_ordinaire(vm, a, cle, d);
}

bool booleen(const Value& v) { return v.is_bool(); }
bool fonction_ou_rien(const Value& v) { return v.is_undefined() || est_fonction(v); }

}  // namespace

// %DefineOwn(O, P, champs, valeur, ecrivable, getter, setter, enumerable,
// configurable, jeter) : [[DefineOwnProperty]](P, Desc, Throw = jeter). Un REJET
// est une TypeError NOMMÉE si `jeter` est vrai (defineProperty, defineProperties,
// create), et rend `false` sinon (Walk de JSON.parse, §15.12.2 : Throw = false) ;
// toute AUTRE erreur (RangeError d'une `length`, « trop de propriétés », un défaut
// de l'amorce) lève dans les deux cas. Rend `true` si la définition a eu lieu.
Completion intr_define_own(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value o = arg(argv, argc, 0), p = arg(argv, argc, 1), ch = arg(argv, argc, 2);
  if (!o.is_object() || !p.is_string() || !ch.is_number() || ch.as_number() < 0 || ch.as_number() > 63 ||
      ch.as_number() != std::floor(ch.as_number()) || !booleen(arg(argv, argc, 4)) ||
      !fonction_ou_rien(arg(argv, argc, 5)) || !fonction_ou_rien(arg(argv, argc, 6)) ||
      !booleen(arg(argv, argc, 7)) || !booleen(arg(argv, argc, 8)) || !booleen(arg(argv, argc, 9)))
    return defaut(vm, u"%DefineOwn(O, P, champs, valeur, ecrivable, getter, setter, enumerable, configurable, jeter)");
  Descripteur d;
  d.champs = static_cast<uint32_t>(ch.as_number());
  d.valeur = arg(argv, argc, 3);
  d.ecrivable = arg(argv, argc, 4).as_bool();
  d.getter = arg(argv, argc, 5);
  d.setter = arg(argv, argc, 6);
  d.enumerable = arg(argv, argc, 7).as_bool();
  d.configurable = arg(argv, argc, 8).as_bool();
  d.jeter = arg(argv, argc, 9).as_bool();
  if (d.accesseur() && d.donnees()) return defaut(vm, u"%DefineOwn : un descripteur à la fois de données et d'accesseur");
  Obj* x = o.as_obj();
  Completion r = x->cell_kind() == CellKind::Arr ? definir_dans_tableau(vm, static_cast<Arr*>(x), p.as_str(), d)
                                                 : definir_ordinaire(vm, x, p.as_str(), d);
  if (r.kind == Completion::Kind::Normal && r.value.is_undefined()) r.value = Value::boolean(true);
  return r;
}

// %GetOwnPropDesc(O, P) (ES5.1 §15.2.3.3 étapes 3-4, §8.10.4) : undefined, ou un
// objet NEUF {value, writable, enumerable, configurable} / {get, set, enumerable,
// configurable}, chaque propriété {W, E, C}. Les virtuelles comprises. Seules
// des allocations : aucun objet préexistant n'est écrit.
Completion intr_get_own_prop_desc(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value o = arg(argv, argc, 0), p = arg(argv, argc, 1);
  if (!o.is_object() || !p.is_string()) return defaut(vm, u"%GetOwnPropDesc(O, P)");
  const Actuelle c = propre(vm, o.as_obj(), p.as_str());
  if (!c.presente) return native_value(Value::undefined());
  Heap& h = vm.heap();
  Value valeur = c.valeur;
  if (c.est_unite) {
    Str* u = h.new_string(std::u16string_view(&c.unite, 1));
    if (u == nullptr) return native_heap_refusal();
    valeur = Value::string(u);
  }
  PlainObj* r = h.new_object(vm.intrinsics().object_proto);
  if (r == nullptr) return native_heap_refusal();
  const bool ok = c.accesseur
                      ? r->add_own(h, vm.atome(Vm::kDescGet), c.getter, kDefaultData) &&
                            r->add_own(h, vm.atome(Vm::kDescSet), c.setter, kDefaultData)
                      : r->add_own(h, vm.atome(Vm::kDescValue), valeur, kDefaultData) &&
                            r->add_own(h, vm.atome(Vm::kDescWritable), Value::boolean(c.ecrivable), kDefaultData);
  if (!ok || !r->add_own(h, vm.atome(Vm::kDescEnumerable), Value::boolean(c.enumerable), kDefaultData) ||
      !r->add_own(h, vm.atome(Vm::kDescConfigurable), Value::boolean(c.configurable), kDefaultData))
    return native_heap_refusal();
  return native_value(Value::object(r));
}

// %ObjectCreate(proto) (ES5.1 §15.2.3.5 étapes 2-3) : un objet neuf de prototype
// `proto` (un objet, ou null -- l'habillage a levé sinon).
Completion intr_object_create(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value p = arg(argv, argc, 0);
  if (!p.is_object() && !p.is_null()) return defaut(vm, u"%ObjectCreate(proto)");
  PlainObj* o = vm.heap().new_object(p.is_null() ? nullptr : p.as_obj());
  if (o == nullptr) return native_heap_refusal();
  return native_value(Value::object(o));
}

// %RegisterHelper(nom, f) : une aide de l'amorce que la MACHINE appelle (§12.1).
// Une seule aujourd'hui : "ArrayLikeToDense" (CreateListFromArrayLike d'`apply`).
Completion intr_register_helper(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value n = arg(argv, argc, 0), f = arg(argv, argc, 1);
  if (!n.is_string() || !est_fonction(f) || n.as_str()->view() != u"ArrayLikeToDense")
    return defaut(vm, u"%RegisterHelper(\"ArrayLikeToDense\", fonction)");
  vm.set_array_like_helper_for_natives(static_cast<Fun*>(f.as_obj()));
  return native_value(Value::undefined());
}

// %DenseAppend(a, v) : ajoute `v` en queue d'un Arr de l'amorce, SANS [[Put]] --
// une liste interne de la norme (CreateListFromArrayLike, les descripteurs lus de
// defineProperties) : aucun mutateur d'indice hérité ne doit tourner. PRÉCONDITION
// (un défaut de l'amorce sinon) : un tableau sans trou ni clé d'indice, extensible.
Completion intr_dense_append(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value a = arg(argv, argc, 0);
  if (!a.is_object() || a.as_obj()->cell_kind() != CellKind::Arr) return defaut(vm, u"%DenseAppend(tableau, valeur)");
  Arr* t = static_cast<Arr*>(a.as_obj());
  if (t->dense().size() != t->length() || t->has_index_keys() || !t->extensible() || !t->length_writable())
    return defaut(vm, u"%DenseAppend : un tableau qui n'est pas une liste dense");
  if (!t->put_index(vm.heap(), static_cast<uint32_t>(t->dense().size()), arg(argv, argc, 1))) return native_heap_refusal();
  return native_value(Value::undefined());
}


// --- 12c : Array (ES5.1 §15.4) -- le constructeur, isArray, et les intrinsèques
// d'Array.prototype (l'amorce, builtins_boot.cpp) --------------------------------
//
// ⚠️ LES CHEMINS RAPIDES DENSES rendent « non éligible » (faux, undefined, −2)
// quand le receveur n'est pas assez simple : l'amorce retombe alors sur
// l'algorithme de la norme, en JavaScript. Ils ne lisent QUE la partie dense
// (des données ordinaires par construction : gel, scellement, defineProperty
// non ordinaire la dé-spécialisent) et `length` -- jamais une propriété qui peut
// être un accesseur.

namespace {

Arr* comme_tableau(const Value& v) {
  return v.is_object() && v.as_obj()->cell_kind() == CellKind::Arr ? static_cast<Arr*>(v.as_obj()) : nullptr;
}

// LISIBLE EN DENSE : chaque indice < length est une donnée ordinaire de la partie
// dense. Alors [[HasProperty]] et [[Get]] de ces indices ne consultent JAMAIS la
// chaîne de prototypes, et ne peuvent exécuter aucun JavaScript : indexOf, join
// et slice le lisent directement, même gelé ou avec un accesseur hérité.
// dense().size() == length() IMPLIQUE l'absence de clé d'indice propre : une telle
// clé est >= dense().size() (put_index, remove_index) et < length() (set_length,
// put_index) -- l'assert le tient.
bool tableau_dense_lisible(const Arr* a) {
  if (a->dense().size() != a->length()) return false;
  assert(!a->has_index_keys() && "une clé d'indice propre sous length() hors de la partie dense");
  return true;
}

// « DENSE SIMPLE » (12c) : lisible en dense, ET une écriture d'indice ou de
// `length` s'y fait par le chemin de données -- extensible (un ajout d'indice est
// une création, §8.12.5 étape 6), `length` inscriptible (§15.4.5.1 3 et 4.b), et
// AUCUNE clé d'indice sur la chaîne de prototypes (§8.12.4 étapes 3-8 : un
// mutateur d'indice hérité doit être appelé, une donnée héritée non inscriptible
// doit bloquer -- Review Focus n° 2).
// ⚠️ DEUX TERMES de chaine_porte_un_indice (vm.cpp) NE SONT PAS REPRIS, jugés non
// observables ici : (1) la partie DENSE d'un prototype Arr -- ce sont des données
// INSCRIPTIBLES ordinaires, et [[Put]] sur un indice hérité ainsi crée la même
// propriété propre que le chemin de données ; (2) les unités d'une Box String --
// la chaîne d'un Arr est TOUJOURS Array.prototype (un Arr) puis Object.prototype
// (un objet ordinaire) : Heap::new_array ne reçoit qu'intrinsics().array_proto et
// aucun mutateur de prototype n'existe (R7).
bool tableau_dense_simple(const Arr* a) {
  if (!a->extensible() || !a->length_writable() || !tableau_dense_lisible(a)) return false;
  for (const Obj* p = a->prototype(); p != nullptr; p = p->prototype())
    if (p->has_index_keys()) return false;
  return true;
}

// Un entier positif, < 2^32 (un indice, une longueur), passé par l'amorce.
bool entier_u32(const Value& v, uint32_t& out) {
  if (!v.is_number()) return false;
  const double d = v.as_number();
  if (!(d >= 0 && d <= 4294967295.0) || d != std::floor(d)) return false;
  out = static_cast<uint32_t>(d);
  return true;
}

// UN NOUVEAU TABLEAU de prototype Array.prototype, ses `n` premiers éléments
// copiés de `src` (une capacité RÉSERVÉE d'un coup) -- poll toutes les 1 024
// cases : Interrupted ne laisse qu'un déchet, aucun objet préexistant n'est écrit.
Completion copie_dense(Vm& vm, Interrupt& in, const Value* src, size_t n) {
  Heap& h = vm.heap();
  Arr* r = h.new_array(vm.intrinsics().array_proto);
  if (r == nullptr) return native_heap_refusal();
  for (size_t k = 0; k < n; ++k) {
    if ((k & 1023) == 1023) {
      in.poll();
      if (in.stopped()) return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None};
    }
    if (!r->put_index(h, static_cast<uint32_t>(k), src[k])) return native_heap_refusal();
  }
  return native_value(Value::object(r));
}

// L'ASSEMBLAGE LINÉAIRE de join (§15.4.4.5) : chaque élément est une PRIMITIVE
// (undefined et null -> "", ES5.1 étapes 7-8 et 10.c), séparés par `sep`. Une
// seule allocation de chaîne, à la fin ; la longueur bornée par Str::kMaxLength
// (RangeError) AVANT chaque ajout. Poll toutes les 1 024 cases (un ajout est une
// copie bornée par kMaxLength) : rien n'est écrit avant la fin.
Completion assembler(Vm& vm, Interrupt& in, const std::vector<Value>& elems, const Str* sep) {
  std::u16string r;
  for (size_t k = 0; k < elems.size(); ++k) {
    if ((k & 1023) == 1023) {
      in.poll();
      if (in.stopped()) return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None};
    }
    const Value& e = elems[k];
    std::u16string nombre;
    std::u16string_view morceau;
    switch (e.js_type()) {
      case Type::Undefined: case Type::Null: break;
      case Type::Bool: morceau = e.as_bool() ? u"true" : u"false"; break;
      case Type::Number: nombre = nombre_en_texte(e.as_number()); morceau = nombre; break;
      case Type::String: morceau = e.as_str()->view(); break;
      case Type::Object: case Type::Function: return defaut(vm, u"assembler : un élément objet");
    }
    const size_t ajout = (k > 0 ? sep->length() : 0) + morceau.size();
    if (r.size() + ajout > Str::kMaxLength) return native_throw(vm, ErrorKind::RangeError, u"Array.prototype.join : chaîne trop longue");
    if (k > 0) r.append(sep->view());
    r.append(morceau);
  }
  Str* s = vm.heap().new_string(r);
  if (s == nullptr) return native_heap_refusal();
  return native_value(Value::string(s));
}

bool est_primitive(const Value& v) { return !v.is_object(); }

}  // namespace

// Array(…) et new Array(…) (ES5.1 §15.4.1.1, §15.4.2.1-.2) : identiques. Un SEUL
// argument NOMBRE est la longueur (RangeError si ToUint32(n) != n) ; sinon les
// arguments sont les éléments. Un objet neuf : rien de préexistant n'est écrit.
Completion nat_array(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  if (argc == 1 && argv[0].is_number()) {
    const double d = argv[0].as_number();
    const uint32_t n = to_uint32(d);
    if (static_cast<double>(n) != d) return native_throw(vm, ErrorKind::RangeError, u"longueur de tableau invalide");
    Arr* a = vm.heap().new_array(vm.intrinsics().array_proto);
    if (a == nullptr) return native_heap_refusal();
    (void)a->set_length(vm.heap(), n);   // un tableau neuf : rien à tronquer, jamais arrêté
    return native_value(Value::object(a));
  }
  return copie_dense(vm, in, argv, argc);
}

// Array.isArray(arg) (ES5.1 §15.4.3.2) : [[Class]] "Array" -- un Arr, Array.prototype compris.
Completion nat_array_is_array(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return native_value(Value::boolean(comme_tableau(arg(argv, argc, 0)) != nullptr));
}

// %CanPut(o, k) (ES5.1 §8.12.4, et §15.4.5.1 4.b) : pur.
Completion intr_can_put(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value o = arg(argv, argc, 0), k = arg(argv, argc, 1);
  if (!o.is_object() || !k.is_string()) return defaut(vm, u"%CanPut(objet, clé)");
  return native_value(Value::boolean(vm.can_put_for_natives(o.as_obj(), k.as_str())));
}

// %DeleteOrThrow(o, k) : [[Delete]](k, true) -- un refus (non configurable) est
// une TypeError NOMMÉE (§8.12.7 étape 4). Rien n'est écrit avant un refus.
Completion intr_delete_or_throw(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value o = arg(argv, argc, 0), k = arg(argv, argc, 1);
  if (!o.is_object() || !k.is_string()) return defaut(vm, u"%DeleteOrThrow(objet, clé)");
  switch (vm.delete_for_natives(o.as_obj(), k.as_str())) {
    case 1: return native_value(Value::undefined());
    case 0:
      return native_throw(vm, ErrorKind::TypeError,
                          u"suppression refusée : `" + std::u16string(k.as_str()->view()) + u"` n'est pas configurable");
    case -2: return native_throw(vm, ErrorKind::RangeError, u"trop de propriétés sur un objet");
    default: return native_heap_refusal();
  }
}

// %CreateDataIndex(a, i, v) : [[DefineOwnProperty]](i, {v, W, E, C}, true) sur un
// RÉSULTAT de l'amorce (slice, concat, map, filter, splice -- §15.4.4) : jamais
// [[Put]], aucun mutateur hérité n'y tourne. PRÉCONDITION (un défaut sinon) : un
// tableau extensible, `length` inscriptible, écrit SEULEMENT par cette intrinsèque
// et %SetLengthInternal -- chacune de ses propriétés d'indice est alors ordinaire,
// et put_index (l'écriture de données brute) est exactement la définition.
Completion intr_create_data_index(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  uint32_t i = 0;
  if (a == nullptr || !entier_u32(arg(argv, argc, 1), i) || i == 0xFFFFFFFFu || !a->extensible() ||
      !a->length_writable())
    return defaut(vm, u"%CreateDataIndex(tableau, indice, valeur)");
  if (!a->put_index(vm.heap(), i, arg(argv, argc, 2))) return native_heap_refusal();
  return native_value(Value::undefined());
}

// %SetLengthInternal(a, n) : la `length` d'un RÉSULTAT de l'amorce (les mêmes
// préconditions) -- le `new Array(len)` de map (§15.4.4.19 étape 6), et la
// longueur finale de slice, splice et concat (celle de node : ES2015 l'écrit).
Completion intr_set_length_internal(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  uint32_t n = 0;
  if (a == nullptr || !entier_u32(arg(argv, argc, 1), n) || !a->length_writable())
    return defaut(vm, u"%SetLengthInternal(tableau, longueur)");
  const bool entier = a->set_length(vm.heap(), n);   // aucune propriété non configurable : jamais arrêtée
  assert(entier);
  (void)entier;
  return native_value(Value::undefined());
}

// %JoinStrings(parts, sep) : une liste DENSE de l'amorce dont chaque élément est
// une chaîne, assemblée en UNE passe (jamais `r = r + sep + x` : quadratique).
Completion intr_join_strings(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  const Value sep = arg(argv, argc, 1);
  if (a == nullptr || !sep.is_string() || a->dense().size() != a->length())
    return defaut(vm, u"%JoinStrings(liste, séparateur)");
  for (size_t k = 0; k < a->dense().size(); ++k) {
    if ((k & 1023) == 1023) {   // revue de 12c, M4 : la vérification préalable polle aussi
      in.poll();
      if (in.stopped()) return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None};
    }
    if (!a->dense()[k].is_string()) return defaut(vm, u"%JoinStrings : un morceau qui n'est pas une chaîne");
  }
  return assembler(vm, in, a->dense(), sep.as_str());
}

// %ClassString(o) : Object.prototype.toString (§15.2.4.2), le NATIF -- appelable
// même si un script a remplacé la propriété (Array.prototype.toString, §15.4.4.2).
Completion intr_class_string(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return nat_object_proto_to_string(vm, arg(argv, argc, 0), nullptr, 0, in);
}

// %IsArray(x) : [[Class]] "Array" (concat, §15.4.4.4 étape 5.b).
Completion intr_is_array(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt& in) {
  return nat_array_is_array(vm, self, argv, argc, in);
}

// %ArrayPushDense(a, v) : vrai, `v` ajouté (push d'UN élément, §15.4.4.7) ; faux,
// non éligible -- RIEN d'écrit.
Completion intr_array_push_dense(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  if (a == nullptr || !tableau_dense_simple(a) || a->length() == 0xFFFFFFFFu) return native_value(Value::boolean(false));
  if (!a->put_index(vm.heap(), a->length(), arg(argv, argc, 1))) return native_heap_refusal();
  return native_value(Value::boolean(true));
}

namespace {
// pop et shift : `[valeur]` (un tableau neuf, ALLOUÉ D'ABORD), puis le retrait.
// Un tableau vide rend `[undefined]` sans rien écrire (§15.4.4.6 étape 4 et
// §15.4.4.9 étape 3 : `length` réécrite à 0 -- la même valeur).
Completion retirer_un(Vm& vm, const Value* argv, size_t argc, bool en_tete) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  if (a == nullptr || !tableau_dense_simple(a)) return native_value(Value::undefined());
  Heap& h = vm.heap();
  Arr* r = h.new_array(vm.intrinsics().array_proto);
  if (r == nullptr) return native_heap_refusal();
  const size_t n = a->dense().size();
  const Value v = n == 0 ? Value() : a->dense()[en_tete ? 0 : n - 1];
  if (!r->put_index(h, 0, v)) return native_heap_refusal();
  // ÉCRIRE ENSUITE : ni l'une ni l'autre n'alloue (rétrécir garde la capacité).
  if (n > 0) {
    const bool ok = en_tete ? a->splice_dense(h, 0, 1, nullptr, 0) : a->set_length(h, static_cast<uint32_t>(n - 1));
    assert(ok);
    (void)ok;
  }
  return native_value(Value::object(r));
}
}  // namespace

// %ArrayPopDense(a) : `[valeur]`, ou undefined si non éligible (§15.4.4.6).
Completion intr_array_pop_dense(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return retirer_un(vm, argv, argc, false);
}

// %ArrayShiftDense(a) : `[valeur]`, ou undefined si non éligible (§15.4.4.9).
Completion intr_array_shift_dense(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return retirer_un(vm, argv, argc, true);
}

// %ArrayUnshiftDense(a, items) : vrai, les éléments de la liste `items` mis en
// tête (§15.4.4.13) ; faux, non éligible (ou une longueur > 2^32 - 1 : la norme
// lève alors à l'écriture de `length`, après avoir écrit les indices).
Completion intr_array_unshift_dense(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  Arr* items = comme_tableau(arg(argv, argc, 1));
  if (items == nullptr || items->dense().size() != items->length() || items == a)
    return defaut(vm, u"%ArrayUnshiftDense(tableau, liste)");
  if (a == nullptr || !tableau_dense_simple(a) ||
      static_cast<uint64_t>(a->length()) + items->length() > 0xFFFFFFFFull)
    return native_value(Value::boolean(false));
  if (!a->splice_dense(vm.heap(), 0, 0, items->dense().data(), items->dense().size())) return native_heap_refusal();
  return native_value(Value::boolean(true));
}

// %ArraySliceDense(a, debut, fin) : un tableau NEUF des cases [debut, fin)
// (§15.4.4.10), ou undefined si non éligible -- y compris fin > length : la
// norme y laisserait des trous, l'algorithme général les fait.
Completion intr_array_slice_dense(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  uint32_t debut = 0, fin = 0;
  if (!entier_u32(arg(argv, argc, 1), debut) || !entier_u32(arg(argv, argc, 2), fin))
    return defaut(vm, u"%ArraySliceDense(tableau, début, fin)");
  if (a == nullptr || !tableau_dense_lisible(a) || fin > a->length()) return native_value(Value::undefined());
  if (debut >= fin) return copie_dense(vm, in, nullptr, 0);
  return copie_dense(vm, in, a->dense().data() + debut, fin - debut);
}

// %ArraySpliceDense(a, debut, n, items, len) : le tableau NEUF des `n` cases
// retirées en `debut`, `items` mis à leur place (§15.4.4.12) ; undefined si non
// éligible. `len` est la longueur que l'amorce a LUE (étape 3) AVANT de convertir
// start et deleteCount, qui peuvent exécuter du JavaScript : si le tableau a
// changé depuis, l'algorithme général (qui travaille sur `len`) décide.
Completion intr_array_splice_dense(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  Arr* items = comme_tableau(arg(argv, argc, 3));
  uint32_t debut = 0, n = 0, len = 0;
  if (!entier_u32(arg(argv, argc, 1), debut) || !entier_u32(arg(argv, argc, 2), n) ||
      !entier_u32(arg(argv, argc, 4), len) || items == nullptr || items->dense().size() != items->length() ||
      items == a)
    return defaut(vm, u"%ArraySpliceDense(tableau, début, nombre, liste, longueur)");
  if (a == nullptr || !tableau_dense_simple(a) || a->length() != len || debut > len || n > len - debut ||
      static_cast<uint64_t>(len) - n + items->length() > 0xFFFFFFFFull)
    return native_value(Value::undefined());
  // ALLOUER D'ABORD : le résultat (Interrupted possible : rien d'écrit encore).
  const Completion r = copie_dense(vm, in, a->dense().data() + debut, n);
  if (r.kind != Completion::Kind::Normal) return r;
  // ÉCRIRE ENSUITE : splice_dense réserve avant d'écrire (faux : `a` intact, le résultat est un déchet).
  if (!a->splice_dense(vm.heap(), debut, n, items->dense().data(), items->dense().size())) return native_heap_refusal();
  return r;
}

// %ArrayReverseDense(a) : vrai, inversé en place (§15.4.4.8) ; faux, non éligible.
Completion intr_array_reverse_dense(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  if (a == nullptr || !tableau_dense_simple(a)) return native_value(Value::boolean(false));
  a->reverse_dense();
  return native_value(Value::boolean(true));
}

// %ArrayIndexOfDense(a, v, depuis, sens, len) : l'indice de la première case `=== v`
// (§11.9.6) depuis `depuis`, vers le haut (sens 1, indexOf §15.4.4.14) ou vers
// le bas (sens −1, lastIndexOf §15.4.4.15), −1 si aucune ; −2 si non éligible.
// `len` : la longueur LUE avant ToInteger(fromIndex) (qui peut exécuter du JS) --
// la recherche ne va pas au-delà, comme la norme. Poll toutes les 1 024 cases ;
// aucune écriture, Interrupted se rejoue.
Completion intr_array_index_of_dense(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  const Value v = arg(argv, argc, 1), d = arg(argv, argc, 2), s = arg(argv, argc, 3);
  uint32_t len = 0;
  if (!d.is_number() || d.as_number() != std::floor(d.as_number()) || !s.is_number() ||
      (s.as_number() != 1 && s.as_number() != -1) || !entier_u32(arg(argv, argc, 4), len))
    return defaut(vm, u"%ArrayIndexOfDense(tableau, valeur, depuis, sens, longueur)");
  if (a == nullptr || !tableau_dense_lisible(a)) return native_value(Value::number(-2));
  const std::vector<Value>& e = a->dense();
  const double fin = std::min<double>(len, static_cast<double>(e.size()));   // les cases >= fin : absentes pour la norme
  uint64_t tours = 0;
  if (s.as_number() > 0) {
    for (double k = std::max(0.0, d.as_number()); k < fin; ++k) {
      if ((++tours & 1023) == 0) {
        in.poll();
        if (in.stopped()) return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None};
      }
      if (strict_equals(e[static_cast<size_t>(k)], v)) return native_value(Value::number(k));
    }
  } else {
    for (double k = std::min(d.as_number(), fin - 1); k >= 0; --k) {
      if ((++tours & 1023) == 0) {
        in.poll();
        if (in.stopped()) return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None};
      }
      if (strict_equals(e[static_cast<size_t>(k)], v)) return native_value(Value::number(k));
    }
  }
  return native_value(Value::number(-1));
}

// %ArrayJoinPrimitives(a, sep, len) : join (§15.4.4.5) d'un tableau lisible en
// dense dont CHAQUE élément est une primitive (ToString est alors pur), de
// longueur `len` (lue avant ToString(separator), étape 2 avant l'étape 4 : un
// séparateur qui allonge le tableau n'ajoute rien) ; undefined sinon -- le
// toString d'un élément objet est du JavaScript.
Completion intr_array_join_primitives(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  Arr* a = comme_tableau(arg(argv, argc, 0));
  const Value sep = arg(argv, argc, 1);
  uint32_t len = 0;
  if (!sep.is_string() || !entier_u32(arg(argv, argc, 2), len)) return defaut(vm, u"%ArrayJoinPrimitives(tableau, séparateur, longueur)");
  if (a == nullptr || !tableau_dense_lisible(a) || a->length() != len) return native_value(Value::undefined());
  const std::vector<Value>& e = a->dense();
  for (size_t k = 0; k < e.size(); ++k) {
    if ((k & 1023) == 1023) {
      in.poll();
      if (in.stopped()) return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None};
    }
    if (!est_primitive(e[k])) return native_value(Value::undefined());
  }
  return assembler(vm, in, e, sep.as_str());
}

}  // namespace sshos::web::js
