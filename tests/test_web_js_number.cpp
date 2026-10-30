// ToString / ToNumber DES NOMBRES (tâche 10a de la phase B). §6.4 de la spec.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web::js;
using jstest::en_utf8;

namespace {
std::string t(double d) { return en_utf8(nombre_en_texte(d)); }

// LA RÉFÉRENCE EXHAUSTIVE (§6.4) : précision par précision, TROIS candidats --
// le mantisse arrondi et ses voisins ±1 sur le dernier chiffre --, garder la
// première précision dont un candidat se relit. Lente et sûre : c'est elle que
// la forme livrée (std::to_chars) doit égaler en LONGUEUR.
int chiffres_les_plus_courts(double x) {
  char buf[64];
  for (int p = 1; p <= 17; ++p) {
    std::snprintf(buf, sizeof buf, "%.*e", p - 1, x);
    if (std::strtod(buf, nullptr) == x) return p;
    // Mantisse entière M (p chiffres) et exposant : essayer M-1 et M+1.
    const char* e = std::strchr(buf, 'e');
    std::string m;
    for (const char* q = buf; q < e; ++q) if (*q >= '0' && *q <= '9') m += *q;
    const long long M = std::atoll(m.c_str());
    for (long long v : {M - 1, M + 1}) {
      if (v <= 0) continue;
      std::string s = std::to_string(v);
      if (static_cast<int>(s.size()) != p) continue;   // une retenue change p : déjà vue
      std::string cand = s.substr(0, 1) + (p > 1 ? "." + s.substr(1) : std::string()) + e;
      if (std::strtod(cand.c_str(), nullptr) == x) return p;
    }
  }
  return 17;
}

// Les chiffres SIGNIFICATIFS d'un texte JS : sans signe, point, exposant, ni
// zéros de tête ou de queue (« 100 » compte 1, comme « 1e2 »).
int significatifs(const std::string& s) {
  std::string c;
  for (char ch : s) { if (ch == 'e') break; if (ch >= '0' && ch <= '9') c += ch; }
  const size_t a = c.find_first_not_of('0');
  if (a == std::string::npos) return 1;
  const size_t b = c.find_last_not_of('0');
  return static_cast<int>(b - a + 1);
}
}  // namespace

TEST(web_js_number_to_string_has_the_mandatory_cases) {
  CHECK_EQ(t(0.1 + 0.2), std::string("0.30000000000000004"));
  CHECK_EQ(t(1e20), std::string("100000000000000000000"));
  CHECK_EQ(t(1e21), std::string("1e+21"));                 // D.2 m27 : n = 22 > 21
  CHECK_EQ(t(1e-6), std::string("0.000001"));
  CHECK_EQ(t(1e-7), std::string("1e-7"));                  // jamais 1e-07
  CHECK_EQ(t(-0.0), std::string("0"));
  CHECK_EQ(t(std::nan("")), std::string("NaN"));
  CHECK_EQ(t(HUGE_VAL), std::string("Infinity"));
  CHECK_EQ(t(-HUGE_VAL), std::string("-Infinity"));
  CHECK_EQ(t(5e-324), std::string("5e-324"));
  CHECK_EQ(t(9007199254740992.0), std::string("9007199254740992"));
  CHECK_EQ(t(std::ldexp(1.0, -24)), std::string("5.960464477539063e-8"));    // 16 chiffres, pas 17
  CHECK_EQ(t(std::ldexp(1.0, -44)), std::string("5.684341886080802e-14"));
  CHECK_EQ(t(123.456), std::string("123.456"));
  CHECK_EQ(t(-1.5e-10), std::string("-1.5e-10"));
}

// ⚠️ L'ALLER-RETOUR NE SUFFIT PAS (§6.4) : il ne voit que la relecture, jamais
// la LONGUEUR. Ce cas compare la longueur à la recherche exhaustive sur TOUTES
// les puissances de deux (2^-1074 .. 2^1023 : 2 098 valeurs), où l'intervalle
// d'arrondi est asymétrique.
TEST(web_js_number_to_string_is_the_shortest_on_every_power_of_two) {
  int faux = 0, n = 0;
  for (int e = -1074; e <= 1023; ++e, ++n) {
    const double x = std::ldexp(1.0, e);
    const std::string s = t(x);
    if (std::strtod(s.c_str(), nullptr) != x || significatifs(s) != chiffres_les_plus_courts(x)) {
      if (faux++ < 3) std::printf("    2^%d : %s (attendu %d chiffres)\n", e, s.c_str(), chiffres_les_plus_courts(x));
    }
  }
  CHECK_EQ(n, 2098);
  CHECK_EQ(faux, 0);
}

TEST(web_js_number_to_string_is_the_shortest_on_drawn_doubles) {
  uint64_t s = 0x9E3779B97F4A7C15ULL;
  int faux = 0;
  for (int i = 0; i < 20000; ++i) {
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    double x;
    std::memcpy(&x, &s, sizeof x);
    if (!std::isfinite(x)) continue;
    const std::string r = t(x);
    if (std::strtod(r.c_str(), nullptr) != x || significatifs(r) != chiffres_les_plus_courts(x)) ++faux;
  }
  CHECK_EQ(faux, 0);
}

TEST(web_js_number_string_to_number_follows_the_grammar) {
  CHECK_EQ(texte_en_nombre(u" 12 "), 12.0);
  CHECK_EQ(texte_en_nombre(u""), 0.0);
  CHECK_EQ(texte_en_nombre(u"  7 ﻿ "), 7.0);
  CHECK_EQ(texte_en_nombre(u"0x1F"), 31.0);
  CHECK(std::isnan(texte_en_nombre(u"-0x1F")));      // l'hexadécimal n'a pas de signe
  CHECK(std::isnan(texte_en_nombre(u"1e")));
  CHECK(std::isnan(texte_en_nombre(u"inf")));         // strtod l'accepterait
  CHECK(std::isnan(texte_en_nombre(u"0x1p3")));
  CHECK_EQ(texte_en_nombre(u"-Infinity"), -HUGE_VAL);
  CHECK_EQ(texte_en_nombre(u".5"), 0.5);
  CHECK_EQ(texte_en_nombre(u"5."), 5.0);
  CHECK(std::isnan(texte_en_nombre(u".")));
  CHECK(est_blanc(u'\uFEFF') && est_blanc(u' ') && !est_blanc(u'\u180E') && !est_blanc(u'x'));
}

TEST(web_js_number_to_string_with_a_radix) {
  CHECK_EQ(en_utf8(nombre_en_base(255, 16)), std::string("ff"));
  CHECK_EQ(en_utf8(nombre_en_base(-255, 36)), std::string("-73"));
  CHECK_EQ(en_utf8(nombre_en_base(0.5, 2)), std::string("0.1"));
  CHECK_EQ(en_utf8(nombre_en_base(-0.5, 2)), std::string("-0.1"));
  CHECK_EQ(en_utf8(nombre_en_base(3.5, 16)), std::string("3.8"));
  CHECK_EQ(en_utf8(nombre_en_base(std::ldexp(1.0, 60), 2)), "1" + std::string(60, '0'));   // > 2^53 : EXACT
  CHECK_EQ(en_utf8(nombre_en_base(0, 7)), std::string("0"));
  CHECK_EQ(en_utf8(nombre_en_base(std::nan(""), 2)), std::string("NaN"));
  CHECK_EQ(en_utf8(nombre_en_base(-HUGE_VAL, 2)), std::string("-Infinity"));
  CHECK_EQ(en_utf8(nombre_en_base(0.1, 10)), std::string("0.1"));
  // ⚠️ Les bases qui ne terminent pas (3, 7, 36) : seule la condition d'arrêt
  // `fraction >= delta` les borne là où V8 s'arrête -- avec `fraction > 0` le
  // texte de 0.1 en base 3 se prolonge de quatre chiffres. Valeurs relevées
  // dans node (V8).
  CHECK_EQ(en_utf8(nombre_en_base(0.1, 3)), std::string("0.0022002200220022002200220022002201"));
  CHECK_EQ(en_utf8(nombre_en_base(0.1, 7)), std::string("0.04620462046204620463"));
  CHECK_EQ(en_utf8(nombre_en_base(0.1, 36)), std::string("0.3lllllllllm"));
  // En base 2 la relecture est EXACTE (chaque chiffre est une puissance de deux) :
  // le texte de 0.1 doit se relire en 0.1.
  const std::string b = en_utf8(nombre_en_base(0.1, 2));
  double v = 0;
  int pos = -1;
  for (size_t i = b.find('.') + 1; i < b.size(); ++i, --pos) if (b[i] == '1') v += std::ldexp(1.0, pos);
  CHECK_EQ(v, 0.1);
}

TEST(web_js_number_the_machine_still_writes_its_numbers) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"'' + (0.1 + 0.2)"), std::string("0.30000000000000004"));
  CHECK_EQ(jstest::ev(vm, u"'' + 1e21"), std::string("1e+21"));
  CHECK_EQ(jstest::ev(vm, u"+'  0x10 '"), std::string("16"));
}

// ======================= 11f : Number, Boolean, Math et les globales =======================
// Les attendus numériques ci-dessous sont ceux de node (V8) ; là où ES5.1 et V8 divergent, c'est
// ES5.1 qui gagne et le cas le dit.

TEST(web_js_number_to_fixed_takes_the_larger_n_on_a_tie) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"(0.5).toFixed(0) + ',' + (2.5).toFixed(0) + ',' + (0.25).toFixed(1) + ',' + (-2.5).toFixed(0)"),
           std::string("1,3,0.3,-3"));
  CHECK_EQ(jstest::ev(vm, u"(1.005).toFixed(2) + ',' + (1.45).toFixed(1) + ',' + (1e21).toFixed(2) + ',' + (0).toFixed(2)"),
           std::string("1.00,1.4,1e+21,0.00"));
  CHECK_EQ(jstest::ev(vm, u"(123.456).toExponential(2) + ',' + (0).toExponential() + ',' + (1.5).toPrecision(1)"),
           std::string("1.23e+2,0e+0,2"));
  CHECK_EQ(jstest::ev(vm, u"(255).toString(16) + (255).toString() + (0.5).toString(2)"), std::string("ff2550.1"));
  CHECK_EQ(jstest::ev(vm, u"(1).toFixed(21)"), std::string("THROW"));
  CHECK_EQ(jstest::ev(vm, u"Number.prototype.toPrecision.call('x', { valueOf: function(){ throw 1 } })"), std::string("THROW"));
  CHECK_EQ(jstest::ev(vm, u"var log = ''; try { Number.prototype.toPrecision.call('x', { valueOf: function(){ log += 'v'; return 1 } }) }"
                          u" catch (e) {} log"), std::string(""));   // Verif AVANT l'argument (§15.7.4.7 étape 1)
}

TEST(web_js_number_to_fixed_to_exponential_to_precision_rounding_and_edges) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"(1.255).toFixed(2) + ',' + (10.5).toFixed(0) + ',' + (1e20).toFixed(2) + ',' + (-1.5).toFixed(0) + ',' + (5e-324).toFixed(20) + ',' + (123.456).toFixed()"),
           std::string("1.25,11,100000000000000000000.00,-2,0.00000000000000000000,123"));
  CHECK_EQ(jstest::ev(vm, u"(-0).toFixed(2) + ',' + (-0.0001).toFixed(2) + ',' + (NaN).toFixed(2) + ',' + (Infinity).toFixed(2)"),
           std::string("0.00,-0.00,NaN,Infinity"));
  CHECK_EQ(jstest::ev(vm, u"(25).toExponential(0) + ',' + (0.000123).toExponential(1) + ',' + (-1.5e300).toExponential() + ',' + (0).toExponential(2)"),
           std::string("3e+1,1.2e-4,-1.5e+300,0.00e+0"));
  CHECK_EQ(jstest::ev(vm, u"(123456).toPrecision(2) + ',' + (0.000001234).toPrecision(2) + ',' + (0.0000001234).toPrecision(2) + ',' + (1e21).toPrecision(3)"),
           std::string("1.2e+5,0.0000012,1.2e-7,1.00e+21"));
  CHECK_EQ(jstest::ev(vm, u"(99.99).toPrecision(3) + ',' + (0).toPrecision(3) + ',' + (1.25).toPrecision(2) + ',' + (123.456).toPrecision(21)"),
           std::string("100,0.00,1.3,123.456000000000003070"));
  // NaN et ±Infinity répondent AVANT le contrôle de l'intervalle (§15.7.4.6 étapes 3-5, §15.7.4.7 étapes 4-6).
  CHECK_EQ(jstest::ev(vm, u"(1.5).toPrecision() + ',' + (NaN).toPrecision(0) + ',' + (Infinity).toExponential(99) + ',' + (NaN).toExponential(99)"),
           std::string("1.5,NaN,Infinity,NaN"));
  CHECK_EQ(jstest::ev(vm, u"(1).toExponential(21)"), std::string("THROW"));
  CHECK_EQ(jstest::ev(vm, u"(1).toPrecision(0)"), std::string("THROW"));
  CHECK_EQ(jstest::ev(vm, u"(1).toPrecision(22)"), std::string("THROW"));
  CHECK_EQ(jstest::ev(vm, u"(1).toFixed(-1)"), std::string("THROW"));
}

// ⚠️ ES5.1 GAGNE SUR NODE : toFixed convertit f et le contrôle (§15.7.4.5 étapes 1-2) AVANT « this
// Number value » (étape 3) -- node (ES2015+) contrôle `this` d'abord et rend TypeError dans les deux cas.
TEST(web_js_number_to_fixed_converts_its_argument_before_checking_this) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"var log = ''; try { Number.prototype.toFixed.call('x', { valueOf: function(){ log += 'v'; return 1 } }) }"
                          u" catch (e) { log += e.name } log"), std::string("vTypeError"));
  CHECK_EQ(jstest::ev(vm, u"var r; try { Number.prototype.toFixed.call('x', 99) } catch (e) { r = e.name } r"), std::string("RangeError"));
  CHECK_EQ(jstest::ev(vm, u"var r; try { Number.prototype.toFixed.call('x', 1) } catch (e) { r = e.name } r"), std::string("TypeError"));
  CHECK_EQ(jstest::ev(vm, u"Number.prototype.toFixed.call(new Number(1.5), 1)"), std::string("1.5"));
}

TEST(web_js_number_prototype_methods_check_their_receiver) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"(5).toString(36) + ',' + (-255).toString(2) + ',' + (255).toString(undefined) + ',' + (10).toLocaleString() + ',' + new Number(7).valueOf()"),
           std::string("5,-11111111,255,10,7"));
  CHECK_EQ(jstest::ev(vm, u"var r = ''; try { (1).toString(1) } catch (e) { r += e.name } try { (1).toString(37) } catch (e) { r += e.name } r"),
           std::string("RangeErrorRangeError"));
  CHECK_EQ(jstest::ev(vm, u"var r; try { Number.prototype.toString.call('x') } catch (e) { r = e.name } r"), std::string("TypeError"));
  CHECK_EQ(jstest::ev(vm, u"var r; try { Number.prototype.valueOf.call({}) } catch (e) { r = e.name } r"), std::string("TypeError"));
  CHECK_EQ(jstest::ev(vm, u"Number.prototype.valueOf()"), std::string("0"));   // le prototype est lui-même un objet Number
  CHECK_EQ(jstest::ev(vm, u"Object.prototype.toString.call(Number.prototype) + Object.prototype.toString.call(Boolean.prototype)"),
           std::string("[object Number][object Boolean]"));
}

TEST(web_js_number_constructors_and_constants) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"'' + Number() + ',' + Number('  12 ') + ',' + Number(undefined) + ',' + Number(null) + ',' + Number('0x10') + ',' + Number({ valueOf: function(){ return 5 } })"),
           std::string("0,12,NaN,0,16,5"));
  CHECK_EQ(jstest::ev(vm, u"'' + Boolean() + ',' + Boolean('') + ',' + Boolean('0') + ',' + new Boolean(true).toString() + ',' + Boolean.prototype.valueOf.call(new Boolean(false))"),
           std::string("false,false,true,true,false"));
  CHECK_EQ(jstest::ev(vm, u"'' + Number.MAX_VALUE + ',' + Number.MIN_VALUE + ',' + Number.NEGATIVE_INFINITY + ',' + Number.POSITIVE_INFINITY + ',' + Number.NaN"),
           std::string("1.7976931348623157e+308,5e-324,-Infinity,Infinity,NaN"));
  CHECK_EQ(jstest::ev(vm, u"'' + Math.PI + ',' + Math.E + ',' + Math.SQRT1_2 + ',' + Math.LN10 + ',' + Math.LOG2E + ',' + Math.LOG10E + ',' + Math.LN2 + ',' + Math.SQRT2"),
           std::string("3.141592653589793,2.718281828459045,0.7071067811865476,2.302585092994046,1.4426950408889634,0.4342944819032518,0.6931471805599453,1.4142135623730951"));
  // Les constantes : ni inscriptibles, ni énumérables, ni configurables.
  CHECK_EQ(jstest::ev(vm, u"Math.PI = 3; Number.MAX_VALUE = 1; delete Math.E; '' + Math.PI + (Number.MAX_VALUE > 1) + (typeof Math.E)"),
           std::string("3.141592653589793truenumber"));
  CHECK_EQ(jstest::ev(vm, u"var n = 0; for (var k in Math) n++; for (var k in Number) n++; n"), std::string("0"));
  CHECK_EQ(jstest::ev(vm, u"typeof Math + typeof Number + typeof Boolean + typeof parseInt + typeof escape"), std::string("objectfunctionfunctionfunctionfunction"));
  CHECK_EQ(jstest::ev(vm, u"'' + Number.length + parseInt.length + Math.max.length + Math.atan2.length + Number.prototype.toFixed.length + isNaN.length + Boolean.length"),
           std::string("1222111"));
  CHECK_EQ(jstest::ev(vm, u"Math = 1; Math"), std::string("1"));   // inscriptible, configurable
}

TEST(web_js_number_math_has_its_es51_edges) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"'' + Math.round(0.49999999999999994) + Math.round(-0.4) + (1 / Math.round(-0.4)) + Math.round(2.5) + Math.round(-2.5)"),
           std::string("00-Infinity3-2"));   // ⚠️ floor(x + 0.5) rend 1 pour le premier
  CHECK_EQ(jstest::ev(vm, u"'' + Math.pow(1, NaN) + Math.pow(1, Infinity) + Math.pow(-1, -Infinity)"), std::string("NaNNaNNaN"));   // C rend 1
  CHECK_EQ(jstest::ev(vm, u"'' + Math.max() + Math.min() + Math.max(1, NaN, 3) + (1 / Math.max(-0, 0))"),
           std::string("-InfinityInfinityNaNInfinity"));
  CHECK_EQ(jstest::ev(vm, u"Object.prototype.toString.call(Math)"), std::string("[object Math]"));
}

TEST(web_js_number_math_functions_convert_and_compute) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"'' + Math.abs(-3) + ',' + Math.ceil(-0.5) + '|' + (1 / Math.ceil(-0.5)) + ',' + Math.floor(-0.5) + ',' + Math.sqrt(-1) + ',' + Math.atan2(1, 1)"),
           std::string("3,0|-Infinity,-1,NaN,0.7853981633974483"));
  CHECK_EQ(jstest::ev(vm, u"'' + Math.max(1, undefined) + ',' + Math.min(0, -0) + '|' + (1 / Math.min(0, -0)) + ',' + Math.abs('-2') + ',' + Math.abs()"),
           std::string("NaN,0|-Infinity,2,NaN"));
  CHECK_EQ(jstest::ev(vm, u"'' + Math.round(1e300) + ',' + Math.round(4503599627370495.5) + ',' + Math.round(-0.5) + '|' + (1 / Math.round(-0.5)) + ',' + Math.round(0.5) + ',' + Math.round(NaN)"),
           std::string("1e+300,4503599627370496,0|-Infinity,1,NaN"));
  CHECK_EQ(jstest::ev(vm, u"'' + Math.pow(2, 10) + ',' + Math.pow(NaN, 0) + ',' + Math.pow(0, -1) + ',' + Math.pow(2, NaN) + ',' + Math.pow(-8, 1/3)"),
           std::string("1024,1,Infinity,NaN,NaN"));
  CHECK_EQ(jstest::ev(vm, u"'' + Math.sin(0) + Math.cos(0) + Math.tan(0) + Math.exp(0) + Math.log(1) + Math.asin(0) + Math.acos(1) + Math.atan(0) + Math.floor(1.9)"),
           std::string("010100001"));
  // L'ordre des conversions : valueOf de chaque argument, dans l'ordre, une fois.
  CHECK_EQ(jstest::ev(vm, u"var l = ''; Math.max({ valueOf: function(){ l += 'a'; return 1 } }, { valueOf: function(){ l += 'b'; return 2 } }); l"),
           std::string("ab"));
  // max/min au-delà du 7e argument (le `reste`).
  CHECK_EQ(jstest::ev(vm, u"'' + Math.max(1, 2, 3, 4, 5, 6, 7, 8, 9, '10') + Math.min(9, 8, 7, 6, 5, 4, 3, 2, 1, -1)"), std::string("10-1"));
}

TEST(web_js_number_globals_parse_and_encode) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('08') + parseInt('0x1f') + parseInt('1f', 16) + parseInt('  -12px') + parseInt('z', 37)"),
           std::string("83131-12NaN"));
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('123456789012345678901234567890')"), std::string("1.2345678901234568e+29"));
  CHECK_EQ(jstest::ev(vm, u"'' + parseFloat('3.14abc') + parseFloat('-Infinityx') + parseFloat('0x10') + parseFloat('.5e1')"),
           std::string("3.14-Infinity05"));
  CHECK_EQ(jstest::ev(vm, u"isNaN('x') + ',' + isFinite('1e3')"), std::string("true,true"));
  CHECK_EQ(jstest::ev(vm, u"encodeURIComponent('a b&é/') + encodeURI('a b&é/')"), std::string("a%20b%26%C3%A9%2Fa%20b&%C3%A9/"));
  // decodeURIComponent décode `%2F` (son ensemble réservé est VIDE, §15.1.3.2) ; decodeURI le garde.
  CHECK_EQ(jstest::ev(vm, u"decodeURIComponent('%C3%A9%2F') + decodeURI('%2F')"), std::string("é/%2F"));
  CHECK_EQ(jstest::ev_err(vm, u"encodeURIComponent('\\uD800')").rfind("URIError", 0), 0u);   // le nom vient du prototype
  CHECK_EQ(jstest::ev(vm, u"var r = 'ok'; try { decodeURIComponent('%C3') } catch (e) { r = 'err' } r"), std::string("err"));
  CHECK_EQ(jstest::ev(vm, u"escape('a b+é') + unescape('%u00E9%41')"), std::string("a%20b+%E9éA"));
  CHECK_EQ(jstest::ev(vm, u"new Number(3) + 1 + typeof new Boolean(false) + !!new Boolean(false)"), std::string("4objecttrue"));
  // LE LIEN CONSTRUCTEUR <-> PROTOTYPE (kLiensDeConstructeurs, 11b), pour les deux.
  CHECK_EQ(jstest::ev(vm, u"var p = Number.prototype; Number.prototype = 1; '' + (Number.prototype === p) + (p.constructor === Number)"),
           std::string("truetrue"));
  CHECK_EQ(jstest::ev(vm, u"var q = Boolean.prototype; Boolean.prototype = 1; '' + (Boolean.prototype === q) + (q.constructor === Boolean)"),
           std::string("truetrue"));
}

TEST(web_js_number_parse_int_and_parse_float_edges) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"'' + parseFloat('  +1.e3x') + ',' + parseFloat('1e') + ',' + parseFloat('1e+') + ',' + parseFloat('.') + ',' + parseFloat('-.5') + ',' + parseFloat('-0') + '|' + (1 / parseFloat('-0')) + ',' + parseFloat('Infinit')"),
           std::string("1000,1,1,NaN,-0.5,0|-Infinity,NaN"));
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('  0x') + ',' + parseInt('0x10', 10) + ',' + parseInt('11', 2) + ',' + parseInt('7', 8) + ',' + parseInt(undefined, 36) + ',' + parseInt('-0') + ',' + (1 / parseInt('-0'))"),
           std::string("NaN,0,3,7,86464843759093,0,-Infinity"));
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('12', 1) + ',' + parseInt('9', 0) + ',' + parseInt('0x1f', 16) + ',' + parseInt('0x1f', 0) + ',' + parseInt('1e3') + ',' + parseInt('12', 4294967312)"),
           std::string("NaN,9,31,31,1,18"));   // 4294967312 = 2^32 + 16 : ToInt32 -> 16
  CHECK_EQ(jstest::ev(vm, u"'' + isNaN() + isNaN(null) + isFinite() + isFinite(Infinity) + isNaN({ valueOf: function(){ return 1 } })"),
           std::string("truefalsefalsefalsefalse"));
}

TEST(web_js_number_uri_functions_follow_the_reserved_sets) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"encodeURIComponent('\\uD83D\\uDE00') + ',' + encodeURI(';/?:@&=+$,#-_.!~*()\\'') + ',' + encodeURIComponent(';/?:@&=+$,#-_.!~*()\\'')"),
           std::string("%F0%9F%98%80,;/?:@&=+$,#-_.!~*()',%3B%2F%3F%3A%40%26%3D%2B%24%2C%23-_.!~*()'"));
  CHECK_EQ(jstest::ev(vm, u"decodeURI('%3B%2f%23%41%e2%82%ac') + ',' + decodeURIComponent('%F0%9F%98%80').length + ',' + decodeURIComponent('%3B%23')"),
           std::string("%3B%2f%23A\xE2\x82\xAC,2,;#"));
  // Chaque forme mal formée lève une URIError.
  const char16_t* const mauvais[] = {u"%", u"%4", u"%zz", u"%80", u"%C0%80", u"%ED%A0%80", u"%F8%80%80%80%80",
                                     u"%E2%82", u"%C3%28", u"%F4%90%80%80", u"%C3%A9%", u"abc%E2%82%AC%E2"};
  for (const char16_t* s : mauvais) {
    const std::u16string src = std::u16string(u"var r = 'ok'; try { decodeURIComponent('") + s + u"') } catch (e) { r = e.name } r";
    CHECK_EQ(jstest::ev(vm, src), std::string("URIError"));
  }
  CHECK_EQ(jstest::ev(vm, u"var r = ''; try { encodeURI('\\uDC00') } catch (e) { r += e.name } try { encodeURI('\\uD800x') } catch (e) { r += e.name }"
                          u" try { encodeURI('ab\\uD800') } catch (e) { r += e.name } r"), std::string("URIErrorURIErrorURIError"));
  CHECK_EQ(jstest::ev(vm, u"escape('\\u0100 @*_+-./~!') + ',' + unescape('%zz%u12%4') + ',' + unescape('%u0100%E9') + ',' + escape(undefined)"),
           std::string("%u0100%20@*_+-./%7E%21,%zz%u12%4,\xC4\x80\xC3\xA9,undefined"));
  CHECK_EQ(jstest::ev(vm, u"decodeURIComponent(encodeURIComponent('h\\u00e9llo \\u20ac \\uD83D\\uDE00 /?'))  === 'h\\u00e9llo \\u20ac \\uD83D\\uDE00 /?'"), std::string("true"));
}

// Les natifs URI bouclent : un Stop qui tombe DANS le natif lui rend la main (Interrupted, avant tout
// effet), et la reprise rend le bon résultat. 2^23 unités -> 8 192 consultations au moins.
TEST(web_js_number_encode_uri_component_on_8_mi_units_yields_to_a_stop) {
  Heap h;
  Vm vm(h);
  REQUIRE(jstest::ev(vm, u"var s = 'a'; while (s.length < 8388608) s += s; s.length") == "8388608");
  int appels = 0;
  sshos::web::Interrupt in([&] { return ++appels == 2; });
  const Completion c = vm.eval(u"encodeURIComponent(s).length", in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  CHECK(appels >= 2);
  sshos::web::Interrupt suite;
  const Completion d = vm.resume(suite);
  REQUIRE(d.kind == Completion::Kind::Normal);
  CHECK_EQ(d.value.as_number(), 8388608.0);
}

TEST(web_js_number_decode_uri_component_on_8_mi_units_yields_to_a_stop) {
  // Les lettres seules : c'est la branche ordinaire qui doit consulter.
  {
    Heap h0;
    Vm vm0(h0);
    REQUIRE(jstest::ev(vm0, u"var s = 'a'; while (s.length < 8388608) s += s; s.length") == "8388608");
    int appels0 = 0;
    sshos::web::Interrupt in0([&] { return ++appels0 == 2; });
    CHECK(vm0.eval(u"decodeURI(s).length", in0).kind == Completion::Kind::Interrupted);
  }
  Heap h;
  Vm vm(h);
  REQUIRE(jstest::ev(vm, u"var s = '%41a'; while (s.length < 8388608) s += s; s.length") == "8388608");   // 4 * 2^21
  int appels = 0;
  sshos::web::Interrupt in([&] { return ++appels == 2; });
  const Completion c = vm.eval(u"decodeURIComponent(s).length", in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  sshos::web::Interrupt suite;
  const Completion d = vm.resume(suite);
  REQUIRE(d.kind == Completion::Kind::Normal);
  CHECK_EQ(d.value.as_number(), 4194304.0);   // « Aa » par groupe
}

// Que des « %XX » : c'est la branche du pourcentage qui doit consulter (le test précédent mêle des lettres).
TEST(web_js_number_decode_uri_component_of_pure_escapes_yields_to_a_stop) {
  Heap h;
  Vm vm(h);
  REQUIRE(jstest::ev(vm, u"var s = '%41'; while (s.length < 6000000) s += s; s.length") == "6291456");   // 3 * 2^21
  int appels = 0;
  sshos::web::Interrupt in([&] { return ++appels == 2; });
  const Completion c = vm.eval(u"decodeURIComponent(s).length", in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  sshos::web::Interrupt suite;
  const Completion d = vm.resume(suite);
  REQUIRE(d.kind == Completion::Kind::Normal);
  CHECK_EQ(d.value.as_number(), 2097152.0);
}

TEST(web_js_number_escape_on_8_mi_units_yields_to_a_stop) {
  Heap h;
  Vm vm(h);
  REQUIRE(jstest::ev(vm, u"var s = 'a'; while (s.length < 8388608) s += s; s.length") == "8388608");
  int appels = 0;
  sshos::web::Interrupt in([&] { return ++appels == 2; });
  const Completion c = vm.eval(u"escape(s).length", in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  sshos::web::Interrupt suite;
  const Completion d = vm.resume(suite);
  REQUIRE(d.kind == Completion::Kind::Normal);
  CHECK_EQ(d.value.as_number(), 8388608.0);
}

TEST(web_js_number_unescape_on_8_mi_units_yields_to_a_stop) {
  Heap h;
  Vm vm(h);
  REQUIRE(jstest::ev(vm, u"var s = 'a'; while (s.length < 8388608) s += s; s.length") == "8388608");
  int appels = 0;
  sshos::web::Interrupt in([&] { return ++appels == 2; });
  const Completion c = vm.eval(u"unescape(s).length", in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  sshos::web::Interrupt suite;
  const Completion d = vm.resume(suite);
  REQUIRE(d.kind == Completion::Kind::Normal);
  CHECK_EQ(d.value.as_number(), 8388608.0);
}

// parseInt EXACT pour les bases 2, 4, 8, 16 et 32 (ES5.1 §15.1.2.2) : un seul arrondi, au plus proche,
// pair sur l'égalité exacte. L'accumulation v = v*16 + d en double arrondit à CHAQUE pas.
// Attendus mesurés dans node (V8).
TEST(web_js_number_parse_int_is_exact_for_power_of_two_radixes) {
  Heap h;
  Vm vm(h);
  // 0x1000000000000081 = 2^60 + 129, qui s'arrondit à 2^60 + 256 (l'accumulation rend 2^60).
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('1000000000000081', 16)"), std::string("1152921504606847200"));
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('0x1000000000000081')"), std::string("1152921504606847200"));
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('1000000000000000000000000000000000000000000000000000010000001', 2)"),
           std::string("1152921504606847200"));
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('100000000000000000201', 8)"), std::string("1152921504606847200"));
  // L'égalité exacte (-> pair) et le bit COLLANT, au-delà comme en deçà des 64 premiers bits.
  const std::u16string z = u"function z(n) { var r = ''; while (n--) r += '0'; return r } ";
  CHECK_EQ(jstest::ev(vm, z + u"'' + parseInt('1' + z(52) + '1', 2) + ',' + parseInt('1' + z(52) + '11', 2)"),
           std::string("9007199254740992,18014398509481988"));
  CHECK_EQ(jstest::ev(vm, z + u"'' + parseInt('1' + z(52) + '1' + z(30) + '1', 2) + ',' + parseInt('1' + z(52) + '1' + z(80) + '1', 2)"),
           std::string("1.934281311383407e+25,2.1778071482940066e+40"));
  CHECK_EQ(jstest::ev(vm, z + u"'' + parseInt('2' + z(15) + '1', 16) + ',' + parseInt('0000000000000000000000000000000000000000ff', 16)"),
           std::string("36893488147419103000,255"));
  // Base 10 : exacte aussi (strtod des chiffres).
  CHECK_EQ(jstest::ev(vm, u"'' + parseInt('9007199254740993') + ',' + parseInt('123456789012345678901234567890')"),
           std::string("9007199254740992,1.2345678901234568e+29"));
  // Un exposant énorme sature à Infinity (ldexp), sans boucle.
  CHECK_EQ(jstest::ev(vm, z + u"'' + parseInt('1' + z(2000), 2) + parseInt('-1' + z(2000), 2)"), std::string("Infinity-Infinity"));
  // La batterie : égalités exactes et bits collants tirés au hasard.
  struct Ligne { const char16_t* expr; const char* attendu; };
  const Ligne batterie[] = {
      {u"'' + parseInt('1700025762072270176000040', 8)", "8.854832983577043e+21"},
      {u"'' + parseInt('f1uue3qt5dl000000000', 32)", "5.9664652889736824e+29"},
      {u"'' + parseInt('7clj2qhrabogg00000', 32)", "2.8612238664515728e+26"},
      {u"'' + parseInt('8826b2b0be3a7c00000000000', 16)", "6.741879097346656e+29"},
      {u"'' + parseInt('4hsovvmlkmsg0000000', 32)", "5.644210188508375e+27"},
      {u"'' + parseInt('1001132213333201312000332012000', 4)", "1179556041898320400"},
      {u"'' + parseInt('bj86qcbi8f100', 32)", "13375931011566109000"},
      {u"'' + parseInt('2t952vabnso80000200000', 32)", "1.1825433749234636e+32"},
      {u"'' + parseInt('lv8rp7p27f2000000000000', 32)", "2.8528309937337904e+34"},
      {u"'' + parseInt('3ur3eanmnd280', 32)", "4570149037209454600"},
      {u"'' + parseInt('f1e9a18deb161c00000001', 16)", "2.9245441406972183e+26"},
      {u"'' + parseInt('56010231154122313300000000000', 8)", "1.1126036746078462e+26"},
      {u"'' + parseInt('13244d254ac8af8000020000000', 16)", "2.42651169843165e+31"},
      {u"'' + parseInt('efv1o6afrvp0000000000', 32)", "1.8379763702181122e+31"},
      {u"'' + parseInt('10101000011101001111011001011000000101010010010000100100000000000001000000', 2)", "1.2429924099934797e+22"},
      {u"'' + parseInt('1e531b3dcd9b448000020000', 16)", "9.385019781630304e+27"},
      {u"'' + parseInt('5t7voeo1u3eg008', 32)", "6.982084143735987e+21"},
      {u"'' + parseInt('131001231030113021003300221200000000100000000000', 4)", "3.593326274380281e+28"},
      {u"'' + parseInt('22102202332221131332120021300000000000000000000000', 4)", "8.15241135674619e+29"},
      {u"'' + parseInt('1111010001101111001001111100100010001110111100000001110000000000000000000000010', 2)", "5.7715393855535e+23"},
      {u"'' + parseInt('thn5brbmh5200000000000', 32)", "1.1988475894098471e+33"},
      {u"'' + parseInt('1111101001101000011000110111101011000101100001101100010000000000000000000000000000000000000', 2)", "2.421795328737314e+27"},
      {u"'' + parseInt('ggj4r196bcm020', 32)", "609432556569023500000"},
      {u"'' + parseInt('ch6iaim8lt7000000000', 32)", "4.96668230037194e+29"},
  };
  for (const Ligne& l : batterie) CHECK_EQ(jstest::ev(vm, l.expr), std::string(l.attendu));
}

TEST(web_js_number_parse_int_yields_to_a_stop_in_both_loops) {
  Heap h;
  Vm vm(h);
  // Les blancs de tête.
  REQUIRE(jstest::ev(vm, u"var b = ' '; while (b.length < 8388607) b += b; b = b.slice(0, 8388607) + '7'; b.length") == "8388608");
  int appels = 0;
  sshos::web::Interrupt in([&] { return ++appels == 2; });
  CHECK(vm.eval(u"parseInt(b)", in).kind == Completion::Kind::Interrupted);
  sshos::web::Interrupt suite;
  const Completion d = vm.resume(suite);
  REQUIRE(d.kind == Completion::Kind::Normal);
  CHECK_EQ(d.value.as_number(), 7.0);
  // Les chiffres.
  REQUIRE(jstest::ev(vm, u"var c = '1'; while (c.length < 8388608) c += c; c.length") == "8388608");
  int appels2 = 0;
  sshos::web::Interrupt in2([&] { return ++appels2 == 2; });
  CHECK(vm.eval(u"parseInt(c, 16)", in2).kind == Completion::Kind::Interrupted);
  sshos::web::Interrupt suite2;
  const Completion e = vm.resume(suite2);
  REQUIRE(e.kind == Completion::Kind::Normal);
  CHECK(std::isinf(e.value.as_number()));
}

// Un « %XX » consomme 3 unités, une séquence de 4 octets en consomme 12 : le compteur de travail
// compte les unités LUES. 12 * 2^19 = 6 291 456 unités -> 6 144 poll(), soit 24 consultations de la
// Source (une sur Interrupt::kPollInterval = 256) ; compté 3 par séquence, on n'en ferait que 6 et un
// Stop à la 12e ne tomberait jamais.
TEST(web_js_number_decode_uri_counts_every_unit_of_a_four_octet_sequence) {
  Heap h;
  Vm vm(h);
  REQUIRE(jstest::ev(vm, u"var s = '%F0%9F%98%80'; while (s.length < 6000000) s += s; s.length") == "6291456");
  int appels = 0;
  sshos::web::Interrupt in([&] { return ++appels == 12; });
  CHECK(vm.eval(u"decodeURIComponent(s).length", in).kind == Completion::Kind::Interrupted);
  sshos::web::Interrupt suite;
  const Completion d = vm.resume(suite);
  REQUIRE(d.kind == Completion::Kind::Normal);
  CHECK_EQ(d.value.as_number(), 1048576.0);   // 2^19 paires de substituts
}

TEST(web_js_number_math_atan2_keeps_the_signed_zeros) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"'' + Math.atan2(-0, -0) + ',' + Math.atan2(0, -0) + ',' + (1 / Math.atan2(-0, 0)) + ',' + (1 / Math.atan2(0, 0))"),
           std::string("-3.141592653589793,3.141592653589793,-Infinity,Infinity"));
}

TEST(web_js_number_natives_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"var r = ''; for (var i = 0; i < 12; i++) r += (i / 3).toFixed(2) + encodeURIComponent('é' + i) + Math.max(i, 3) + new Number(i); r.length > 100"),
           std::string("true"));
}

// --- DÉPLACÉS DE 11a ET 11b : ils lisent `Number.prototype`, qui n'existe comme
// EXPRESSION qu'ici (le code exercé -- lire sur number_proto, push_frame,
// Object.prototype.toString d'une primitive -- est livré par 11a et 11b). ---
TEST(web_js_number_a_primitive_number_finds_its_prototype_and_a_boxed_this) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev(vm, u"Number.prototype.g = function(){ return 'N' }; (4).g()"), std::string("N"));
  CHECK_EQ(jstest::ev(vm, u"Number.prototype.t = function(){ return typeof this }; (1).t()"), std::string("object"));
  CHECK_EQ(jstest::ev(vm, u"var t = ({}).toString; Number.prototype.t = t; (5).t()"), std::string("[object Number]"));
}
