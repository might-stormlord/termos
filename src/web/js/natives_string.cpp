// src/web/js/natives_string.cpp -- LES NATIFS DE String (ES5.1 §15.5), la
// colonne C++ : pure manipulation de `Str` (§12.1). split et replace sont des
// habillages JS (12b) ; match et search attendent le satellite RegExp.
// ⚠️ Un natif n'appelle JAMAIS de JavaScript (§9.5) : le receveur (ToString,
// CheckObjectCoercible) et les arguments arrivent CONVERTIS par le répartiteur ;
// un `undefined` d'argument arrive tel quel et le natif applique la norme.
// Toute chaîne neuve par new_string ; au plafond, native_heap_refusal() (aucune
// écriture : rejouable).
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>

#include "web/js/casse.hpp"
#include "web/js/native.hpp"
#include "web/js/number.hpp"
#include "web/js/vm.hpp"

namespace sshos::web::js {

namespace {

Completion interrompu() { return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None}; }

// Le receveur d'un natif non générique : une primitive chaîne, ou une Box String
// (Verif::Chaine l'a vérifié).
Str* chaine_du_receveur(const Value& self) {
  if (self.is_string()) return self.as_str();
  return static_cast<Box*>(self.as_obj())->primitive_value().as_str();
}

// Le receveur des génériques : converti par le répartiteur (Coerce::ToString).
std::u16string_view texte(const Value& v) { return v.as_str()->view(); }

// L'argument i, ou undefined.
Value arg(const Value* argv, size_t argc, size_t i) { return i < argc ? argv[i] : Value(); }

// ToInteger (ES5.1 §9.4) d'un argument déjà converti par ToNumber (undefined
// laissé = NaN -> 0). ±infini est conservé.
double en_entier(const Value& v) {
  if (!v.is_number()) return 0;
  const double d = v.as_number();
  if (std::isnan(d)) return 0;
  if (std::isinf(d)) return d;
  return std::trunc(d);
}

double borne(double x, double lo, double hi) { return x < lo ? lo : (x > hi ? hi : x); }

Completion rendre(Vm& vm, std::u16string_view s) {
  Str* r = vm.heap().new_string(s);
  if (r == nullptr) return native_heap_refusal();
  return native_value(Value::string(r));
}

// Une chaîne d'UNE unité : internée (au plus 65 536 noms, purgés par la
// collecte) -- `s.charAt(i)` en boucle n'alloue pas une cellule par appel.
Completion rendre_unite(Vm& vm, char16_t u) {
  Str* r = vm.heap().intern(std::u16string_view(&u, 1));
  if (r == nullptr) return native_heap_refusal();
  return native_value(Value::string(r));
}

Completion tronc(Vm& vm, std::u16string_view s, double de, double a) {
  if (!(a > de)) return rendre(vm, u"");
  return rendre(vm, s.substr(static_cast<size_t>(de), static_cast<size_t>(a - de)));
}

// indexOf / lastIndexOf : le compteur de travail est l'unité comparée, pas la
// position -- une aiguille de 4 Mi unités ne se comparerait pas sans poll.
// Pure lecture : interrompre est permis à tout moment.
bool cherche_a(std::u16string_view s, std::u16string_view t, size_t k, Interrupt& in, size_t& travail,
               bool& arret) {
  for (size_t j = 0; j < t.size(); ++j) {
    if ((++travail & 1023) == 0) {
      in.poll();
      if (in.stopped()) { arret = true; return false; }
    }
    if (s[k + j] != t[j]) return false;
  }
  return true;
}

// ToString de l'argument de String(…) : `argc` décide (String() est "").
Completion valeur_de_string(Vm& vm, const Value* argv, size_t argc) {
  if (argc == 0) return rendre(vm, u"");
  if (argv[0].is_undefined()) return native_value(Value::string(vm.atome(Vm::kUndefined)));
  return native_value(argv[0]);
}

}  // namespace

// String(value) et new String(value) (ES5.1 §15.5.1.1, §15.5.2.1). L'argument est
// converti par le répartiteur SAUF undefined : `argc` décide -- String() est "",
// String(undefined) est "undefined".
Completion nat_string(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return valeur_de_string(vm, argv, argc);
}

Completion nat_string_construct(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Completion c = valeur_de_string(vm, argv, argc);
  if (c.kind != Completion::Kind::Normal) return c;
  Box* b = vm.to_object_for_natives(c.value);
  if (b == nullptr) return native_heap_refusal();
  return native_value(Value::object(b));
}

// String.fromCharCode(…) (ES5.1 §15.5.3.2) : ToUint16 de chaque argument (converti ToNumber).
Completion nat_string_from_char_code(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  std::u16string r;
  r.reserve(argc);
  for (size_t i = 0; i < argc; ++i) {
    if ((i & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    const double d = argv[i].is_number() ? argv[i].as_number() : std::nan("");
    double u = 0;
    if (std::isfinite(d)) {
      u = std::fmod(std::trunc(d), 65536.0);
      if (u < 0) u += 65536.0;
    }
    r += static_cast<char16_t>(static_cast<uint16_t>(u));
  }
  return rendre(vm, r);
}

// toString / valueOf (ES5.1 §15.5.4.2-.3) : non génériques (Verif::Chaine).
Completion nat_string_proto_to_string(Vm&, const Value& self, const Value*, size_t, Interrupt&) {
  return native_value(Value::string(chaine_du_receveur(self)));
}

Completion nat_string_proto_value_of(Vm&, const Value& self, const Value*, size_t, Interrupt&) {
  return native_value(Value::string(chaine_du_receveur(self)));
}

// charAt / charCodeAt (ES5.1 §15.5.4.4-.5) : ToInteger(pos), undefined -> 0.
Completion nat_string_proto_char_at(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  const std::u16string_view s = texte(self);
  const double p = en_entier(arg(argv, argc, 0));
  if (p < 0 || p >= static_cast<double>(s.size())) return rendre(vm, u"");
  return rendre_unite(vm, s[static_cast<size_t>(p)]);
}

Completion nat_string_proto_char_code_at(Vm&, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  const std::u16string_view s = texte(self);
  const double p = en_entier(arg(argv, argc, 0));
  if (p < 0 || p >= static_cast<double>(s.size())) return native_value(Value::number(std::nan("")));
  return native_value(Value::number(static_cast<double>(s[static_cast<size_t>(p)])));
}

// concat (ES5.1 §15.5.4.6) : le reste est converti ToString (undefined -> "undefined", ici).
Completion nat_string_proto_concat(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt& in) {
  std::u16string r(texte(self));
  for (size_t i = 0; i < argc; ++i) {
    if ((i & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    const std::u16string_view t = argv[i].is_undefined() ? vm.atome(Vm::kUndefined)->view() : texte(argv[i]);
    if (t.size() > Str::kMaxLength - r.size())
      return native_throw(vm, ErrorKind::RangeError, u"String.prototype.concat : chaîne trop longue");
    r += t;
  }
  return rendre(vm, r);
}

// indexOf (ES5.1 §15.5.4.7) : searchString converti ToString (undefined -> "undefined").
Completion nat_string_proto_index_of(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt& in) {
  const std::u16string_view s = texte(self);
  const Value a = arg(argv, argc, 0);
  const std::u16string_view t = a.is_undefined() ? vm.atome(Vm::kUndefined)->view() : texte(a);
  const double len = static_cast<double>(s.size());
  const size_t debut = static_cast<size_t>(borne(en_entier(arg(argv, argc, 1)), 0, len));
  size_t travail = 0;
  for (size_t k = debut; k + t.size() <= s.size(); ++k) {
    if ((++travail & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    bool arret = false;
    if (cherche_a(s, t, k, in, travail, arret)) return native_value(Value::number(static_cast<double>(k)));
    if (arret) return interrompu();
  }
  return native_value(Value::number(-1));
}

// lastIndexOf (ES5.1 §15.5.4.8) : position NaN -> +infini.
Completion nat_string_proto_last_index_of(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt& in) {
  const std::u16string_view s = texte(self);
  const Value a = arg(argv, argc, 0);
  const std::u16string_view t = a.is_undefined() ? vm.atome(Vm::kUndefined)->view() : texte(a);
  const Value p = arg(argv, argc, 1);
  const double len = static_cast<double>(s.size());
  const double nombre = p.is_number() ? p.as_number() : std::nan("");
  const double pos = std::isnan(nombre) ? std::numeric_limits<double>::infinity() : en_entier(p);
  if (t.size() > s.size()) return native_value(Value::number(-1));
  size_t k = static_cast<size_t>(borne(pos, 0, len));
  if (k > s.size() - t.size()) k = s.size() - t.size();
  size_t travail = 0;
  for (;; --k) {
    if ((++travail & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    bool arret = false;
    if (cherche_a(s, t, k, in, travail, arret)) return native_value(Value::number(static_cast<double>(k)));
    if (arret) return interrompu();
    if (k == 0) break;
  }
  return native_value(Value::number(-1));
}

// localeCompare (ES5.1 §15.5.4.9) : l'ordre des unités (la norme le laisse à l'implémentation).
Completion nat_string_proto_locale_compare(Vm&, const Value& self, const Value* argv, size_t argc, Interrupt& in) {
  const std::u16string_view s = texte(self);
  const Value a = arg(argv, argc, 0);
  const std::u16string_view t = a.is_undefined() ? u"undefined" : texte(a);
  const size_t n = std::min(s.size(), t.size());
  for (size_t i = 0; i < n; ++i) {
    if ((i & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    if (s[i] != t[i]) return native_value(Value::number(s[i] < t[i] ? -1 : 1));
  }
  return native_value(Value::number(s.size() < t.size() ? -1 : (s.size() > t.size() ? 1 : 0)));
}

// slice (ES5.1 §15.5.4.13) : indices négatifs depuis la fin ; end undefined = la longueur.
Completion nat_string_proto_slice(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  const std::u16string_view s = texte(self);
  const double len = static_cast<double>(s.size());
  const double d = en_entier(arg(argv, argc, 0));
  const Value e = arg(argv, argc, 1);
  const double f = e.is_undefined() ? len : en_entier(e);
  const double de = d < 0 ? std::max(len + d, 0.0) : std::min(d, len);
  const double a = f < 0 ? std::max(len + f, 0.0) : std::min(f, len);
  return tronc(vm, s, de, a);
}

// substring (ES5.1 §15.5.4.15) : bornes dans [0, len], échangées si besoin.
Completion nat_string_proto_substring(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  const std::u16string_view s = texte(self);
  const double len = static_cast<double>(s.size());
  const Value e = arg(argv, argc, 1);
  const double d = borne(en_entier(arg(argv, argc, 0)), 0, len);
  const double f = e.is_undefined() ? len : borne(en_entier(e), 0, len);
  return tronc(vm, s, std::min(d, f), std::max(d, f));
}

// substr (ES5.1 annexe B.2.3) : length undefined = +infini.
Completion nat_string_proto_substr(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  const std::u16string_view s = texte(self);
  const double len = static_cast<double>(s.size());
  double d = en_entier(arg(argv, argc, 0));
  const Value l = arg(argv, argc, 1);
  const double n = l.is_undefined() ? std::numeric_limits<double>::infinity() : en_entier(l);
  if (d < 0) d = std::max(len + d, 0.0);
  d = std::min(d, len);
  const double r = std::min(std::max(n, 0.0), len - d);
  return tronc(vm, s, d, d + r);
}

namespace {

Completion changer_la_casse(Vm& vm, const Value& self, bool haut, Interrupt& in) {
  std::u16string out;
  const std::u16string_view s = texte(self);
  const Casse c = haut ? vers_majuscules(s, in, out, Str::kMaxLength) : vers_minuscules(s, in, out, Str::kMaxLength);
  if (c == Casse::Interrompu) return interrompu();
  if (c == Casse::TropLongue)
    return native_throw(vm, ErrorKind::RangeError, u"String.prototype.toUpperCase : chaîne trop longue");
  return rendre(vm, out);
}

}  // namespace

// toLowerCase / toUpperCase et les Locale, ALIAS (§20.1 n° 3 ; ES5.1 §15.5.4.16-.19).
Completion nat_string_proto_to_lower_case(Vm& vm, const Value& self, const Value*, size_t, Interrupt& in) {
  return changer_la_casse(vm, self, false, in);
}
Completion nat_string_proto_to_upper_case(Vm& vm, const Value& self, const Value*, size_t, Interrupt& in) {
  return changer_la_casse(vm, self, true, in);
}

// trim (ES5.1 §15.5.4.20) : les blancs de est_blanc (number.hpp).
Completion nat_string_proto_trim(Vm& vm, const Value& self, const Value*, size_t, Interrupt& in) {
  const std::u16string_view s = texte(self);
  size_t a = 0, b = s.size();
  size_t travail = 0;
  while (a < b && est_blanc(s[a])) {
    if ((++travail & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    ++a;
  }
  while (b > a && est_blanc(s[b - 1])) {
    if ((++travail & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    --b;
  }
  return rendre(vm, s.substr(a, b - a));
}

// ⚠️ RETIRÉ PAR R5 (satellite RegExp) : match et search. ES5.1 fait TOUJOURS
// d'un argument un motif (`new RegExp(x)`) ; il n'existe pas de forme à chaîne.
Completion nat_string_proto_match(Vm& vm, const Value&, const Value*, size_t, Interrupt&) {
  return native_throw(vm, ErrorKind::TypeError, u"String.prototype.match arrive avec le satellite RegExp");
}
Completion nat_string_proto_search(Vm& vm, const Value&, const Value*, size_t, Interrupt&) {
  return native_throw(vm, ErrorKind::TypeError, u"String.prototype.search arrive avec le satellite RegExp");
}

}  // namespace sshos::web::js
