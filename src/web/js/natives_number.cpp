// src/web/js/natives_number.cpp -- LES NATIFS DE Number, Boolean, Math ET LES GLOBALES (ES5.1
// §15.1, §15.6-§15.8, annexe B.2.1-.2), la colonne C++ : pure arithmétique et manipulation de `Str`.
// ⚠️ Un natif n'appelle JAMAIS de JavaScript (§9.5) : les arguments arrivent CONVERTIS par le
// répartiteur ; un `undefined` d'argument arrive tel quel et le natif applique la norme (Math le lit
// NaN, parseInt le lit "undefined"). Aucun natif n'écrit sur un objet préexistant : tous rejouables.
// Les natifs qui bouclent sur une donnée (les URI, escape, unescape) appellent in.poll() au moins
// toutes les 1 024 unités et ne rendent Interrupted qu'AVANT tout effet -- ils construisent leur
// résultat dans une chaîne locale, la Str n'est allouée qu'à la fin.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "web/js/native.hpp"
#include "web/js/number.hpp"
#include "web/js/vm.hpp"

namespace sshos::web::js {

namespace {

Completion interrompu() { return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None}; }

Completion rendre(Vm& vm, std::u16string_view s) {
  Str* r = vm.heap().new_string(s);
  if (r == nullptr) return native_heap_refusal();
  return native_value(Value::string(r));
}

Completion rendre_nombre(double d) { return native_value(Value::number(d)); }

// L'argument i, ou undefined.
Value arg(const Value* argv, size_t argc, size_t i) { return i < argc ? argv[i] : Value(); }

// Un argument converti ToNumber par le répartiteur ; `undefined` (non converti) vaut NaN.
double num(const Value* argv, size_t argc, size_t i) {
  const Value v = arg(argv, argc, i);
  return v.is_number() ? v.as_number() : std::nan("");
}

// ToInteger (ES5.1 §9.4) d'une valeur déjà convertie ToNumber ; undefined = NaN -> 0. ±infini est conservé.
double en_entier(const Value& v) {
  if (!v.is_number()) return 0;
  const double d = v.as_number();
  if (std::isnan(d)) return 0;
  if (std::isinf(d)) return d;
  return std::trunc(d);
}

// ToInt32 (ES5.1 §9.5) d'une valeur déjà convertie ToNumber.
int32_t en_int32(const Value& v) {
  const double d = v.is_number() ? v.as_number() : std::nan("");
  if (!std::isfinite(d)) return 0;
  double m = std::fmod(std::trunc(d), 4294967296.0);
  if (m < 0) m += 4294967296.0;
  return static_cast<int32_t>(static_cast<uint32_t>(m));
}

// Le texte d'un argument ToString (undefined non converti -> "undefined").
std::u16string_view texte_de(Vm& vm, const Value& v) {
  return v.is_undefined() ? vm.atome(Vm::kUndefined)->view() : v.as_str()->view();
}

// « this Number value » (ES5.1 §15.7.4) : une primitive, ou une Box Number. nullptr si le receveur n'en est pas.
bool valeur_du_nombre(const Value& self, double& x) {
  if (self.is_number()) { x = self.as_number(); return true; }
  if (self.is_object() && self.as_obj()->cell_kind() == CellKind::Box) {
    const Box* b = static_cast<const Box*>(self.as_obj());
    if (b->box_class() == BoxClass::Number) { x = b->primitive_value().as_number(); return true; }
  }
  return false;
}

bool valeur_du_booleen(const Value& self) {
  if (self.is_bool()) return self.as_bool();
  return static_cast<const Box*>(self.as_obj())->primitive_value().as_bool();   // Verif::Booleen l'a vérifié
}

// Un compteur de travail : poll toutes les 1 024 unités consommées, vrai si le Stop est tombé.
struct Travail {
  Interrupt& in;
  size_t cumul = 0;
  bool arret(size_t unites) {
    cumul += unites;
    if (cumul < 1024) return false;
    cumul %= 1024;
    in.poll();
    return in.stopped();
  }
};

}  // namespace

// ---------------------------------------------------------------- Number

// Number(value) et new Number(value) (ES5.1 §15.7.1.1, §15.7.2.1) : l'argument est converti par le
// répartiteur SAUF undefined ; `argc` décide -- Number() est +0, Number(undefined) est NaN.
Completion nat_number(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return rendre_nombre(argc == 0 ? 0.0 : num(argv, argc, 0));
}

Completion nat_number_construct(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  Box* b = vm.to_object_for_natives(Value::number(argc == 0 ? 0.0 : num(argv, argc, 0)));
  if (b == nullptr) return native_heap_refusal();
  return native_value(Value::object(b));
}

// toString(radix) (ES5.1 §15.7.4.2) : radix undefined -> 10 ; ToInteger hors 2..36 -> RangeError.
Completion nat_number_proto_to_string(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  double x = 0;
  (void)valeur_du_nombre(self, x);   // Verif::Nombre l'a vérifié
  double radix = 10;
  if (!arg(argv, argc, 0).is_undefined()) radix = en_entier(argv[0]);
  if (radix < 2 || radix > 36) return native_throw(vm, ErrorKind::RangeError, u"Number.prototype.toString : la base doit être entre 2 et 36");
  return rendre(vm, nombre_en_base(x, static_cast<int>(radix)));
}

Completion nat_number_proto_to_locale_string(Vm& vm, const Value& self, const Value*, size_t, Interrupt&) {
  double x = 0;
  (void)valeur_du_nombre(self, x);
  return rendre(vm, nombre_en_texte(x));
}

Completion nat_number_proto_value_of(Vm&, const Value& self, const Value*, size_t, Interrupt&) {
  double x = 0;
  (void)valeur_du_nombre(self, x);
  return rendre_nombre(x);
}

// toFixed (ES5.1 §15.7.4.5) : f (étapes 1-2) AVANT « this Number value » (étape 3) -- l'ordre de la
// norme, que node (ES2015+) inverse. Le receveur est donc contrôlé ICI (Verif::Aucune).
Completion nat_number_proto_to_fixed(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  const double f = en_entier(arg(argv, argc, 0));
  if (f < 0 || f > 20) return native_throw(vm, ErrorKind::RangeError, u"Number.prototype.toFixed : les décimales doivent être entre 0 et 20");
  double x = 0;
  if (!valeur_du_nombre(self, x)) return native_throw(vm, ErrorKind::TypeError, u"Number.prototype.toFixed exige un nombre");
  if (!std::isfinite(x)) return rendre(vm, nombre_en_texte(x));
  return rendre(vm, nombre_fixe(x, static_cast<int>(f)));
}

// toExponential (ES5.1 §15.7.4.6) : NaN et ±Infinity répondent AVANT le contrôle de f (étapes 3-5).
Completion nat_number_proto_to_exponential(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  double x = 0;
  (void)valeur_du_nombre(self, x);
  const bool defini = !arg(argv, argc, 0).is_undefined();
  const double f = en_entier(arg(argv, argc, 0));
  if (!std::isfinite(x)) return rendre(vm, nombre_en_texte(x));
  if (f < 0 || f > 20) return native_throw(vm, ErrorKind::RangeError, u"Number.prototype.toExponential : les décimales doivent être entre 0 et 20");
  return rendre(vm, nombre_exponentiel(x, defini ? static_cast<int>(f) : -1));
}

// toPrecision (ES5.1 §15.7.4.7) : precision undefined -> ToString ; NaN et ±Infinity avant le contrôle de p.
Completion nat_number_proto_to_precision(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  double x = 0;
  (void)valeur_du_nombre(self, x);
  if (arg(argv, argc, 0).is_undefined()) return rendre(vm, nombre_en_texte(x));
  const double p = en_entier(argv[0]);
  if (!std::isfinite(x)) return rendre(vm, nombre_en_texte(x));
  if (p < 1 || p > 21) return native_throw(vm, ErrorKind::RangeError, u"Number.prototype.toPrecision : la précision doit être entre 1 et 21");
  return rendre(vm, nombre_precision(x, static_cast<int>(p)));
}

// ---------------------------------------------------------------- Boolean

Completion nat_boolean(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return native_value(Value::boolean(argc != 0 && to_boolean(argv[0])));
}

Completion nat_boolean_construct(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  Box* b = vm.to_object_for_natives(Value::boolean(argc != 0 && to_boolean(argv[0])));
  if (b == nullptr) return native_heap_refusal();
  return native_value(Value::object(b));
}

Completion nat_boolean_proto_to_string(Vm& vm, const Value& self, const Value*, size_t, Interrupt&) {
  return native_value(Value::string(vm.atome(valeur_du_booleen(self) ? Vm::kTrue : Vm::kFalse)));
}

Completion nat_boolean_proto_value_of(Vm&, const Value& self, const Value*, size_t, Interrupt&) {
  return native_value(Value::boolean(valeur_du_booleen(self)));
}

// ---------------------------------------------------------------- Math

#define SSHOS_MATH1(nom, expr)                                                                  \
  Completion nat_math_##nom(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {    \
    const double x = num(argv, argc, 0);                                                        \
    return rendre_nombre(expr);                                                                 \
  }
SSHOS_MATH1(abs, std::fabs(x))
SSHOS_MATH1(acos, std::acos(x))
SSHOS_MATH1(asin, std::asin(x))
SSHOS_MATH1(atan, std::atan(x))
SSHOS_MATH1(ceil, std::ceil(x))
SSHOS_MATH1(cos, std::cos(x))
SSHOS_MATH1(exp, std::exp(x))
SSHOS_MATH1(floor, std::floor(x))
SSHOS_MATH1(log, std::log(x))
SSHOS_MATH1(sin, std::sin(x))
SSHOS_MATH1(sqrt, std::sqrt(x))
SSHOS_MATH1(tan, std::tan(x))
#undef SSHOS_MATH1

Completion nat_math_atan2(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return rendre_nombre(std::atan2(num(argv, argc, 0), num(argv, argc, 1)));
}

// round (ES5.1 §15.8.2.15) : l'entier le plus proche, à égale distance vers +Infinity. ⚠️ PAS
// floor(x + 0.5) : x + 0.5 s'arrondit (0.49999999999999994 + 0.5 == 1) et perd les grands entiers. On
// compare la partie fractionnaire, EXACTE. -0 pour x dans [-0.5, 0) comme pour -0.
Completion nat_math_round(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const double x = num(argv, argc, 0);
  if (!std::isfinite(x) || x == 0) return rendre_nombre(x);
  double r = std::floor(x);
  if (x - r >= 0.5) r += 1;
  if (r == 0 && x < 0) r = -0.0;
  return rendre_nombre(r);
}

// pow (ES5.1 §15.8.2.13) : C99 rend 1 pour pow(1, NaN), pow(1, ±Infinity) et pow(-1, ±Infinity) ;
// ES5.1 rend NaN dès que y est NaN (sauf y = ±0) et quand |x| = 1 et y est infini.
Completion nat_math_pow(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const double x = num(argv, argc, 0), y = num(argv, argc, 1);
  if (y == 0) return rendre_nombre(1);
  if (std::isnan(y)) return rendre_nombre(std::nan(""));
  if (std::isinf(y) && std::fabs(x) == 1) return rendre_nombre(std::nan(""));
  return rendre_nombre(std::pow(x, y));
}

// max / min (ES5.1 §15.8.2.11-.12) : tous les arguments sont déjà convertis (dans l'ordre) ; NaN si
// l'un l'est ; +0 > -0.
namespace {
Completion extremum(const Value* argv, size_t argc, bool haut) {
  double r = haut ? -HUGE_VAL : HUGE_VAL;
  bool nan = false;
  for (size_t i = 0; i < argc; ++i) {
    const double v = num(argv, argc, i);
    if (std::isnan(v)) { nan = true; continue; }
    if (haut ? (v > r || (v == 0 && r == 0 && !std::signbit(v))) : (v < r || (v == 0 && r == 0 && std::signbit(v))))
      r = v;
  }
  return rendre_nombre(nan ? std::nan("") : r);
}
}  // namespace

Completion nat_math_max(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) { return extremum(argv, argc, true); }
Completion nat_math_min(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) { return extremum(argv, argc, false); }

// ---------------------------------------------------------------- les globales numériques

// parseInt (ES5.1 §15.1.2.2) : pas d'octal ; « 0x » seulement pour la base 0 ou 16.
//  - Base 10 : strtod des chiffres, donc l'arrondi EXACT (au plus proche, pair sur l'égalité).
//  - Bases 2, 4, 8, 16, 32 : la norme exige l'exactitude. Les bits sont lus un à un : les 64 premiers
//    significatifs dans un entier, un bit COLLANT pour tout ce qui suit (posé dans le bit de poids
//    faible, 11 bits au-dessous du 53e : il départage correctement l'égalité), puis UN seul arrondi
//    (la conversion uint64 -> double, au plus proche, pair) et ldexp pour l'exposant restant.
//  - Autres bases : accumulation dans un double (approximation permise par la norme).
// POLL : les deux boucles propres (blancs, chiffres) consultent toutes les 1 024 unités. Le strtod de la
// base 10 est TOLÉRÉ sans poll : la chaîne est bornée par Str::kMaxLength (8 Mi), 20 ms mesurés.
Completion nat_parse_int(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  const std::u16string_view s = texte_de(vm, arg(argv, argc, 0));
  Travail travail{in};
  size_t i = 0;
  while (i < s.size() && est_blanc(s[i])) {
    if (travail.arret(1)) return interrompu();
    ++i;
  }
  bool negatif = false;
  if (i < s.size() && (s[i] == u'+' || s[i] == u'-')) { negatif = s[i] == u'-'; ++i; }
  int radix = en_int32(arg(argv, argc, 1));
  bool prefixe = true;
  if (radix != 0) {
    if (radix < 2 || radix > 36) return rendre_nombre(std::nan(""));
    if (radix != 16) prefixe = false;
  } else {
    radix = 10;
  }
  if (prefixe && i + 1 < s.size() && s[i] == u'0' && (s[i + 1] == u'x' || s[i + 1] == u'X')) {
    i += 2;
    radix = 16;
  }
  auto valeur = [](char16_t c) {
    if (c >= u'0' && c <= u'9') return c - u'0';
    if (c >= u'a' && c <= u'z') return c - u'a' + 10;
    if (c >= u'A' && c <= u'Z') return c - u'A' + 10;
    return 99;
  };
  int bits = 0;   // bits par chiffre pour une base puissance de deux
  for (int b = 1; b <= 5; ++b)
    if (radix == (1 << b)) bits = b;
  const size_t debut = i;
  double v = 0;
  uint64_t mantisse = 0;   // les 64 premiers bits significatifs
  int utiles = 0;          // combien de bits dans `mantisse`
  long long reste = 0;     // bits significatifs au-delà des 64
  bool collant = false;
  while (i < s.size() && valeur(s[i]) < radix) {
    if (travail.arret(1)) return interrompu();
    const int d = valeur(s[i]);
    if (bits != 0) {
      for (int j = bits - 1; j >= 0; --j) {
        const unsigned bit = static_cast<unsigned>(d >> j) & 1u;
        if (utiles == 0 && bit == 0) continue;   // zéros de tête
        if (utiles < 64) { mantisse = (mantisse << 1) | bit; ++utiles; }
        else { ++reste; collant = collant || bit != 0; }
      }
    } else {
      v = v * radix + d;
    }
    ++i;
  }
  if (i == debut) return rendre_nombre(std::nan(""));
  if (bits != 0) {
    v = std::ldexp(static_cast<double>(mantisse | (collant ? 1u : 0u)), static_cast<int>(std::min<long long>(reste, 100000)));
  } else if (radix == 10) {
    std::string t;
    t.reserve(i - debut);
    for (size_t j = debut; j < i; ++j) t += static_cast<char>(s[j]);
    v = std::strtod(t.c_str(), nullptr);
  }
  return rendre_nombre(negatif ? -v : v);
}

Completion nat_parse_float(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  size_t lu = 0;
  return rendre_nombre(prefixe_decimal(texte_de(vm, arg(argv, argc, 0)), lu));
}

Completion nat_is_nan(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return native_value(Value::boolean(std::isnan(num(argv, argc, 0))));
}

Completion nat_is_finite(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return native_value(Value::boolean(std::isfinite(num(argv, argc, 0))));
}

// ---------------------------------------------------------------- la famille URI (ES5.1 §15.1.3)

namespace {

bool alnum(char16_t c) { return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9'); }
bool marque(char16_t c) {   // uriMark
  return c == u'-' || c == u'_' || c == u'.' || c == u'!' || c == u'~' || c == u'*' || c == u'\'' || c == u'(' || c == u')';
}
bool reserve(char16_t c) {   // uriReserved
  return c == u';' || c == u'/' || c == u'?' || c == u':' || c == u'@' || c == u'&' || c == u'=' || c == u'+' ||
         c == u'$' || c == u',';
}

Completion uri_mal_forme(Vm& vm) { return native_throw(vm, ErrorKind::URIError, u"URI mal formé"); }

Completion trop_long(Vm& vm, std::u16string_view qui) {
  return native_throw(vm, ErrorKind::RangeError, std::u16string(qui) + u" : chaîne trop longue");
}

// Encode (ES5.1 §15.1.3.4) : `epargnes` = les caractères laissés tels quels en plus de alnum + marques.
Completion encoder(Vm& vm, const Value* argv, size_t argc, Interrupt& in, bool composante) {
  const std::u16string_view s = texte_de(vm, arg(argv, argc, 0));
  static constexpr char16_t kHex[] = u"0123456789ABCDEF";
  std::u16string r;
  r.reserve(s.size());
  Travail t{in};
  for (size_t k = 0; k < s.size(); ++k) {
    if (t.arret(1)) return interrompu();
    const char16_t c = s[k];
    if (alnum(c) || marque(c) || (!composante && (reserve(c) || c == u'#'))) {
      r += c;
      continue;
    }
    uint32_t v = c;
    if (c >= 0xDC00 && c <= 0xDFFF) return uri_mal_forme(vm);
    if (c >= 0xD800 && c <= 0xDBFF) {
      if (k + 1 >= s.size() || s[k + 1] < 0xDC00 || s[k + 1] > 0xDFFF) return uri_mal_forme(vm);
      v = 0x10000 + ((static_cast<uint32_t>(c) - 0xD800) << 10) + (s[k + 1] - 0xDC00);
      ++k;
    }
    uint8_t octets[4];
    int n;
    if (v < 0x80) { octets[0] = static_cast<uint8_t>(v); n = 1; }
    else if (v < 0x800) { octets[0] = static_cast<uint8_t>(0xC0 | (v >> 6)); octets[1] = static_cast<uint8_t>(0x80 | (v & 63)); n = 2; }
    else if (v < 0x10000) {
      octets[0] = static_cast<uint8_t>(0xE0 | (v >> 12)); octets[1] = static_cast<uint8_t>(0x80 | ((v >> 6) & 63));
      octets[2] = static_cast<uint8_t>(0x80 | (v & 63)); n = 3;
    } else {
      octets[0] = static_cast<uint8_t>(0xF0 | (v >> 18)); octets[1] = static_cast<uint8_t>(0x80 | ((v >> 12) & 63));
      octets[2] = static_cast<uint8_t>(0x80 | ((v >> 6) & 63)); octets[3] = static_cast<uint8_t>(0x80 | (v & 63)); n = 4;
    }
    for (int j = 0; j < n; ++j) {
      r += u'%';
      r += kHex[octets[j] >> 4];
      r += kHex[octets[j] & 15];
    }
    if (r.size() > Str::kMaxLength) return trop_long(vm, composante ? u"encodeURIComponent" : u"encodeURI");
  }
  if (r.size() > Str::kMaxLength) return trop_long(vm, composante ? u"encodeURIComponent" : u"encodeURI");
  return rendre(vm, r);
}

int chiffre_hex(char16_t c) {
  if (c >= u'0' && c <= u'9') return c - u'0';
  if (c >= u'a' && c <= u'f') return c - u'a' + 10;
  if (c >= u'A' && c <= u'F') return c - u'A' + 10;
  return -1;
}

// L'octet de « %XX » en s[k..k+2], ou -1.
int octet_en(std::u16string_view s, size_t k) {
  if (k + 3 > s.size()) return -1;
  if (s[k] != u'%') return -1;
  const int h = chiffre_hex(s[k + 1]), l = chiffre_hex(s[k + 2]);
  return h < 0 || l < 0 ? -1 : h * 16 + l;
}

// Decode (ES5.1 §15.1.3.1-.2) : `reserves` = decodeURI garde « %XX » pour un caractère de uriReserved + « # ».
Completion decoder(Vm& vm, const Value* argv, size_t argc, Interrupt& in, bool composante) {
  const std::u16string_view s = texte_de(vm, arg(argv, argc, 0));
  std::u16string r;
  r.reserve(s.size());
  Travail t{in};
  for (size_t k = 0; k < s.size(); ++k) {
    const char16_t c = s[k];
    if (c != u'%') {
      if (t.arret(1)) return interrompu();
      r += c;
      continue;
    }
    const size_t debut = k;
    const int b = octet_en(s, k);
    if (b < 0) return uri_mal_forme(vm);
    k += 2;
    if (b < 0x80) {
      if (t.arret(3)) return interrompu();
      const char16_t ch = static_cast<char16_t>(b);
      if (!composante && (reserve(ch) || ch == u'#')) r.append(s.substr(debut, 3));
      else r += ch;
      continue;
    }
    int n = 0;
    while (n < 5 && (b & (0x80 >> n))) ++n;
    if (n == 1 || n > 4) return uri_mal_forme(vm);
    if (t.arret(3 * static_cast<size_t>(n))) return interrompu();   // « %XX » par octet : 3n unités
    uint32_t v = static_cast<uint32_t>(b) & (0xFF >> (n + 1));
    for (int j = 1; j < n; ++j) {
      ++k;
      const int o = octet_en(s, k);
      if (o < 0 || (o & 0xC0) != 0x80) return uri_mal_forme(vm);
      v = (v << 6) | static_cast<uint32_t>(o & 0x3F);
      k += 2;
    }
    static constexpr uint32_t kMin[] = {0, 0, 0x80, 0x800, 0x10000};   // un codage trop long est mal formé
    if (v < kMin[n] || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return uri_mal_forme(vm);
    if (v < 0x10000) {
      r += static_cast<char16_t>(v);
    } else {
      v -= 0x10000;
      r += static_cast<char16_t>(0xD800 + (v >> 10));
      r += static_cast<char16_t>(0xDC00 + (v & 0x3FF));
    }
  }
  return rendre(vm, r);
}

}  // namespace

Completion nat_encode_uri(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return encoder(vm, argv, argc, in, false);
}
Completion nat_encode_uri_component(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return encoder(vm, argv, argc, in, true);
}
Completion nat_decode_uri(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return decoder(vm, argv, argc, in, false);
}
Completion nat_decode_uri_component(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return decoder(vm, argv, argc, in, true);
}

// escape (ES5.1 annexe B.2.1) : tout sauf « A-Za-z0-9@*_+-./ » ; « %XX » sous 256, sinon « %uXXXX ».
Completion nat_escape(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  const std::u16string_view s = texte_de(vm, arg(argv, argc, 0));
  static constexpr char16_t kHex[] = u"0123456789ABCDEF";
  std::u16string r;
  r.reserve(s.size());
  Travail t{in};
  for (const char16_t c : s) {
    if (t.arret(1)) return interrompu();
    if (alnum(c) || c == u'@' || c == u'*' || c == u'_' || c == u'+' || c == u'-' || c == u'.' || c == u'/') {
      r += c;
    } else if (c < 256) {
      r += u'%'; r += kHex[c >> 4]; r += kHex[c & 15];
    } else {
      r += u"%u"; r += kHex[c >> 12]; r += kHex[(c >> 8) & 15]; r += kHex[(c >> 4) & 15]; r += kHex[c & 15];
    }
    if (r.size() > Str::kMaxLength) return trop_long(vm, u"escape");
  }
  return rendre(vm, r);
}

// unescape (ES5.1 annexe B.2.2) : « %uXXXX » et « %XX » valides ; tout autre « % » reste tel quel.
Completion nat_unescape(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  const std::u16string_view s = texte_de(vm, arg(argv, argc, 0));
  std::u16string r;
  r.reserve(s.size());
  Travail t{in};
  for (size_t k = 0; k < s.size(); ++k) {
    if (t.arret(1)) return interrompu();
    const char16_t c = s[k];
    if (c == u'%') {
      if (k + 6 <= s.size() && s[k + 1] == u'u') {
        const int a = chiffre_hex(s[k + 2]), b = chiffre_hex(s[k + 3]), d = chiffre_hex(s[k + 4]), e = chiffre_hex(s[k + 5]);
        if (a >= 0 && b >= 0 && d >= 0 && e >= 0) {
          r += static_cast<char16_t>((a << 12) | (b << 8) | (d << 4) | e);
          k += 5;
          continue;
        }
      }
      if (k + 3 <= s.size()) {
        const int h = chiffre_hex(s[k + 1]), l = chiffre_hex(s[k + 2]);
        if (h >= 0 && l >= 0) {
          r += static_cast<char16_t>(h * 16 + l);
          k += 2;
          continue;
        }
      }
    }
    r += c;
  }
  return rendre(vm, r);
}

}  // namespace sshos::web::js
