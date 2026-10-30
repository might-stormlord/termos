// src/web/js/natives_string.cpp -- LES NATIFS DE String (ES5.1 §15.5), la
// colonne C++ : pure manipulation de `Str` (§12.1). split, replace, match et
// search sont des habillages JS (12b ; satellite R5 pour les formes à motif).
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
#include <vector>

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
  return rendre(vm, s.substr(static_cast<size_t>(p), 1));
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
    return native_throw(vm, ErrorKind::RangeError, haut ? u"String.prototype.toUpperCase : chaîne trop longue" : u"String.prototype.toLowerCase : chaîne trop longue");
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

// --- 12b : les intrinsèques de chaînes de l'amorce (split et replace sont des
// habillages JS, builtins_boot.cpp). Pures, sur des chaînes DÉJÀ converties par
// l'amorce : elle ne passe jamais par String.prototype, qu'un script écrase. ---

namespace {
bool chaines(const Value* argv, size_t argc, size_t n) {
  for (size_t i = 0; i < n; ++i)
    if (i >= argc || !argv[i].is_string()) return false;
  return true;
}
Completion defaut_amorce(Vm& vm, std::u16string_view quoi) {
  return native_throw(vm, ErrorKind::TypeError, u"défaut de l'amorce : " + std::u16string(quoi));
}
}  // namespace

// %StringIndexOf(s, t, pos) : la recherche d'indexOf (§15.5.4.7), même poll.
Completion intr_string_index_of(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  if (!chaines(argv, argc, 2) || argc < 3 || !argv[2].is_number()) return defaut_amorce(vm, u"%StringIndexOf(s, t, pos)");
  return nat_string_proto_index_of(vm, argv[0], argv + 1, 2, in);
}

// %StringSlice(s, a, b) : slice (§15.5.4.13).
Completion intr_string_slice(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  if (!chaines(argv, argc, 1) || argc < 3 || !argv[1].is_number() || !argv[2].is_number())
    return defaut_amorce(vm, u"%StringSlice(s, a, b)");
  return nat_string_proto_slice(vm, argv[0], argv + 1, 2, in);
}

// %SplitString(s, sep, lim) : ES5.1 §15.5.4.14 étapes 10-16 pour un séparateur
// CHAÎNE (SplitMatch §15.5.4.14 : une comparaison d'unités) ; `""` donne une unité
// par élément. `lim` > 0 (l'habillage rend [] pour 0). Un tableau NEUF : interrompre
// ou refuser n'a aucun effet visible.
Completion intr_split_string(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  if (!chaines(argv, argc, 2) || argc < 3 || !argv[2].is_number()) return defaut_amorce(vm, u"%SplitString(s, sep, lim)");
  const std::u16string_view S = texte(argv[0]), R = texte(argv[1]);
  const double lim = argv[2].as_number();
  Heap& h = vm.heap();
  Arr* a = h.new_array(vm.intrinsics().array_proto);
  if (a == nullptr) return native_heap_refusal();
  auto pousser = [&](size_t de, size_t jusque) {
    Str* t = h.new_string(S.substr(de, jusque - de));
    return t != nullptr && a->put_index(h, static_cast<uint32_t>(a->dense().size()), Value::string(t));
  };
  if (S.empty()) {   // étape 10 : SplitMatch(S, 0, R) réussit ssi R est vide
    if (!R.empty() && !pousser(0, 0)) return native_heap_refusal();
    return native_value(Value::object(a));
  }
  size_t p = 0, q = 0, travail = 0;
  while (q != S.size()) {
    if ((++travail & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    bool arret = false;
    const bool trouve = q + R.size() <= S.size() && cherche_a(S, R, q, in, travail, arret);
    if (arret) return interrompu();
    const size_t e = q + R.size();
    if (!trouve || e == p) {
      ++q;
      continue;
    }
    if (!pousser(p, q)) return native_heap_refusal();
    if (static_cast<double>(a->dense().size()) == lim) return native_value(Value::object(a));
    p = q = e;
  }
  if (!pousser(p, S.size())) return native_heap_refusal();
  return native_value(Value::object(a));
}

// %ExpandReplacement(rep, trouve, pos, s, caps) : ES5.1 §15.5.4.11, tableau 22.
// `caps` : un tableau DENSE des m captures (chaîne ou undefined, l'habillage l'a
// construit), ou undefined -- aucune capture, la forme à chaîne. `$$` -> `$`, `$&`
// -> trouvé, `` $` `` -> ce qui précède, `$'` -> ce qui suit. `$n` (1-9) et `$nn`
// (01-99) ≤ m -> la capture (undefined -> "") ; > m est « implementation-defined » :
// retenu, celui des navigateurs (ES2015 GetSubstitution) -- `$nn` > m mais n ≤ m
// -> la capture n suivie du chiffre ; sinon le texte tel quel. `$0`, `$00` : tels quels.
Completion intr_expand_replacement(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  if (!chaines(argv, argc, 2) || argc < 5 || !argv[2].is_number() || !argv[3].is_string())
    return defaut_amorce(vm, u"%ExpandReplacement(rep, trouve, pos, s, caps)");
  const std::u16string_view rep = texte(argv[0]), m = texte(argv[1]), S = texte(argv[3]);
  const size_t pos = static_cast<size_t>(argv[2].as_number());
  if (pos + m.size() > S.size()) return defaut_amorce(vm, u"%ExpandReplacement : position hors de la chaîne");
  // Les captures, lues en DONNÉES : la partie dense d'un tableau NEUF de l'amorce.
  const std::vector<Value>* caps = nullptr;
  if (!argv[4].is_undefined()) {
    if (!argv[4].is_object() || argv[4].as_obj()->cell_kind() != CellKind::Arr)
      return defaut_amorce(vm, u"%ExpandReplacement : caps n'est pas un tableau");
    const Arr* a = static_cast<const Arr*>(argv[4].as_obj());
    if (a->dense().size() != a->length() || a->has_index_keys())
      return defaut_amorce(vm, u"%ExpandReplacement : caps n'est pas une liste dense");
    for (const Value& v : a->dense())
      if (!v.is_string() && !v.is_undefined()) return defaut_amorce(vm, u"%ExpandReplacement : une capture ni chaîne ni undefined");
    caps = &a->dense();
  }
  const size_t ncaps = caps ? caps->size() : 0;
  auto chiffre = [&](size_t k) { return k < rep.size() && rep[k] >= u'0' && rep[k] <= u'9'; };
  auto capture = [&](size_t n) -> std::u16string_view {   // 1 <= n <= ncaps
    const Value& v = (*caps)[n - 1];
    return v.is_string() ? texte(v) : std::u16string_view();
  };
  std::u16string r;
  for (size_t i = 0; i < rep.size(); ++i) {
    if ((i & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    std::u16string_view ajout = rep.substr(i, 1);
    if (rep[i] == u'$' && i + 1 < rep.size()) {
      const char16_t c = rep[i + 1];
      if (c == u'$') ajout = u"$";
      else if (c == u'&') ajout = m;
      else if (c == u'`') ajout = S.substr(0, pos);
      else if (c == u'\'') ajout = S.substr(pos + m.size());
      if (c == u'$' || c == u'&' || c == u'`' || c == u'\'') ++i;
      else if (chiffre(i + 1)) {
        const size_t n = static_cast<size_t>(c - u'0');
        // `$nn` D'ABORD, mais seulement s'il désigne une capture (nn ≤ m) ; sinon `$n`.
        const size_t nn = chiffre(i + 2) ? n * 10 + static_cast<size_t>(rep[i + 2] - u'0') : 0;
        if (nn >= 1 && nn <= ncaps) {
          ajout = capture(nn);
          i += 2;
        } else if (n >= 1 && n <= ncaps) {
          ajout = capture(n);
          i += 1;
        }
      }
    }
    if (ajout.size() > Str::kMaxLength - std::min(r.size(), Str::kMaxLength))
      return native_throw(vm, ErrorKind::RangeError, u"String.prototype.replace : chaîne trop longue");
    r += ajout;
  }
  return rendre(vm, r);
}

}  // namespace sshos::web::js
