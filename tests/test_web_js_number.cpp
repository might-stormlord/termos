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
