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

Completion rejet(Vm& vm, const Str* cle, std::u16string_view pourquoi) {
  return native_throw(vm, ErrorKind::TypeError,
                      u"Object.defineProperty : `" + std::u16string(cle->view()) + u"` " + std::u16string(pourquoi));
}

Completion rejet_selon(Vm& vm, const Actuelle& c, const Str* cle) {
  return rejet(vm, cle, c.presente ? u"ne peut pas être redéfinie ainsi (non configurable)"
                                   : u"ne peut pas être ajoutée : l'objet n'est pas extensible");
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
  if (v == Verdict::Rejet) return rejet_selon(vm, c, cle);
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
    if (v == Verdict::Rejet) return rejet_selon(vm, c, cle);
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
    if (arretee) {
      erreur = vm.make_error(ErrorKind::TypeError, u"Object.defineProperty : la troncature de `length` bute sur un indice non configurable");
      if (erreur.is_undefined()) return native_heap_refusal();
    }
    // ÉCRIRE ENSUITE.
    if (n != ancienne) (void)a->set_length(h, n);   // faux : arrêtée -- `arretee` l'a prévu
    if (fige && longueur_ecrivable) a->make_length_readonly();
    if (arretee) return Completion{Completion::Kind::Throw, erreur, AbortCause::None};
    return native_value(Value::undefined());
  }
  if (indice_de(cle->view(), i)) {
    if (i >= ancienne && !longueur_ecrivable)                                                       // 4.b
      return rejet(vm, cle, u"ne peut pas être ajoutée au-delà d'une `length` non inscriptible");
    const Actuelle c = propre(vm, a, cle);
    const Verdict v = valider(c, d, a->extensible());
    if (v == Verdict::Rejet) return rejet_selon(vm, c, cle);
    if (v == Verdict::Rien) return native_value(Value::undefined());
    if (i < a->dense().size()) {
      // UNE CASE DENSE : elle devient une propriété ordinaire -- et toute la queue
      // avec elle (despecialiser : SANS trou ; ses clés et ses réserves AVANT la
      // première copie, le tableau INTACT sur un refus). La propriété est alors
      // réelle et configurable : la règle générale l'écrit sans allouer.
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
// configurable) : [[DefineOwnProperty]](P, Desc, true) -- un rejet est une
// TypeError NOMMÉE. Rend undefined (l'habillage rend O).
Completion intr_define_own(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value o = arg(argv, argc, 0), p = arg(argv, argc, 1), ch = arg(argv, argc, 2);
  if (!o.is_object() || !p.is_string() || !ch.is_number() || ch.as_number() < 0 || ch.as_number() > 63 ||
      ch.as_number() != std::floor(ch.as_number()) || !booleen(arg(argv, argc, 4)) ||
      !fonction_ou_rien(arg(argv, argc, 5)) || !fonction_ou_rien(arg(argv, argc, 6)) ||
      !booleen(arg(argv, argc, 7)) || !booleen(arg(argv, argc, 8)))
    return defaut(vm, u"%DefineOwn(O, P, champs, valeur, ecrivable, getter, setter, enumerable, configurable)");
  Descripteur d;
  d.champs = static_cast<uint32_t>(ch.as_number());
  d.valeur = arg(argv, argc, 3);
  d.ecrivable = arg(argv, argc, 4).as_bool();
  d.getter = arg(argv, argc, 5);
  d.setter = arg(argv, argc, 6);
  d.enumerable = arg(argv, argc, 7).as_bool();
  d.configurable = arg(argv, argc, 8).as_bool();
  if (d.accesseur() && d.donnees()) return defaut(vm, u"%DefineOwn : un descripteur à la fois de données et d'accesseur");
  Obj* x = o.as_obj();
  if (x->cell_kind() == CellKind::Arr) return definir_dans_tableau(vm, static_cast<Arr*>(x), p.as_str(), d);
  return definir_ordinaire(vm, x, p.as_str(), d);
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

}  // namespace sshos::web::js
