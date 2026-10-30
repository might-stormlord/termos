// src/web/js/number.cpp -- LES CONVERSIONS NOMBRE <-> TEXTE (§6.4 de la spec).
// Corps déplacés de vm.cpp (phase A) SANS changement, plus nombre_en_base.
#include "web/js/number.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace sshos::web::js {

namespace {
// Copie locale : vm.cpp garde la sienne (elle y sert ailleurs) ; l'exporter
// serait un nom public neuf.
std::u16string large(const std::string& s) { return std::u16string(s.begin(), s.end()); }
}  // namespace

// ToString D'UN NOMBRE (ES5.1 §9.8.1, §6.4 de la spec). ⚠️ « les précisions
// 1 à 17, garder la première qui se relit » N'EST PAS la plus courte : `%.Pg`
// rend le décimal à P chiffres le plus PROCHE, et l'intervalle d'arrondi d'un
// double est asymétrique aux puissances de deux (2^-24 sortait sur 17
// chiffres au lieu de 16).
//
// DEUX CHEMINS (revue finale de la phase A, I3 : la recherche par précisions
// coûtait ~13 µs par appel, jusqu'à 17 × 3 snprintf/strtod) :
//  - un ENTIER de valeur absolue < 2^53 s'écrit en décimal EXACT -- il a au
//    plus 16 chiffres, donc n <= 21 : jamais d'exposant ;
//  - le reste passe par std::to_chars au format scientifique SANS précision :
//    la plus courte représentation qui se relit, et parmi les plus courtes la
//    plus PROCHE (C++17 [charconv.to.chars]) -- exactement ce que §9.8.1
//    désigne. Vérifié contre le repr de Python (même définition) sur les
//    2 098 puissances de deux et 300 000 tirages : 0 différence (rapport du
//    correctif de la revue finale).
// Puis le reformatage de §9.8.1 : exponentiel si n > 21 ou n <= -6, exposant
// sans zéro de remplissage.
std::u16string nombre_en_texte(double d) {
  if (std::isnan(d)) return u"NaN";
  if (d == 0) return u"0";   // -0 aussi (§9.8.1 étape 2)
  if (std::isinf(d)) return d < 0 ? u"-Infinity" : u"Infinity";
  char buf[64];
  if (std::fabs(d) < 9007199254740992.0 && d == std::trunc(d)) {
    const auto r = std::to_chars(buf, buf + sizeof buf, static_cast<long long>(d));
    return std::u16string(buf, r.ptr);
  }
  const double x = std::fabs(d);
  const auto r = std::to_chars(buf, buf + sizeof buf, x, std::chars_format::scientific);
  // « c[.ccc]e±XX » : les chiffres significatifs, puis l'exposant décimal.
  std::string chiffres;
  const char* q = buf;
  for (; q < r.ptr && *q != 'e'; ++q)
    if (*q != '.') chiffres += *q;
  int e = 0;
  const bool negatif = q + 1 < r.ptr && q[1] == '-';
  for (const char* t = q + 2; t < r.ptr; ++t) e = e * 10 + (*t - '0');
  if (negatif) e = -e;
  while (chiffres.size() > 1 && chiffres.back() == '0') chiffres.pop_back();
  const int n = e + 1;   // 10^(n-1) <= x < 10^n
  const int k = static_cast<int>(chiffres.size());
  std::string s;
  if (k <= n && n <= 21) {
    s = chiffres + std::string(static_cast<size_t>(n - k), '0');
  } else if (0 < n && n <= 21) {
    s = chiffres.substr(0, static_cast<size_t>(n)) + "." + chiffres.substr(static_cast<size_t>(n));
  } else if (-6 < n && n <= 0) {
    s = "0." + std::string(static_cast<size_t>(-n), '0') + chiffres;
  } else {
    const int ex = n - 1;
    s = chiffres.substr(0, 1) + (k > 1 ? "." + chiffres.substr(1) : std::string()) + "e" +
        (ex >= 0 ? "+" : "-") + std::to_string(ex >= 0 ? ex : -ex);
  }
  if (d < 0) s = "-" + s;
  return large(s);
}

// ToNumber D'UNE CHAÎNE (ES5.1 §9.3.1) : blancs autour, vide -> 0, Infinity
// signé, hexadécimal sans signe, décimal ; tout le reste -> NaN. La grammaire
// est VÉRIFIÉE avant strtod, qui accepterait aussi "inf", "nan" et "0x1p3".
bool est_blanc(char16_t c) {
  return c == 9 || c == 10 || c == 11 || c == 12 || c == 13 || c == 32 || c == 0xA0 || c == 0x1680 ||
         (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F ||
         c == 0x3000 || c == 0xFEFF;
}

double texte_en_nombre(std::u16string_view s) {
  size_t a = 0, b = s.size();
  while (a < b && est_blanc(s[a])) ++a;
  while (b > a && est_blanc(s[b - 1])) --b;
  if (a == b) return 0;
  std::string t;
  for (size_t i = a; i < b; ++i) {
    if (s[i] > 127) return std::nan("");
    t += static_cast<char>(s[i]);
  }
  if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
    double v = 0;
    for (size_t i = 2; i < t.size(); ++i) {
      const char c = t[i];
      int h;
      if (c >= '0' && c <= '9') h = c - '0';
      else if (c >= 'a' && c <= 'f') h = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') h = c - 'A' + 10;
      else return std::nan("");
      v = v * 16 + h;
    }
    return v;
  }
  size_t i = 0;
  const bool negatif = t[0] == '-';
  if (t[0] == '+' || t[0] == '-') i = 1;
  if (t.compare(i, std::string::npos, "Infinity") == 0)
    return negatif ? -HUGE_VAL : HUGE_VAL;
  size_t entiers = 0, fraction = 0;
  while (i < t.size() && t[i] >= '0' && t[i] <= '9') { ++i; ++entiers; }
  if (i < t.size() && t[i] == '.') {
    ++i;
    while (i < t.size() && t[i] >= '0' && t[i] <= '9') { ++i; ++fraction; }
  }
  if (entiers + fraction == 0) return std::nan("");
  if (i < t.size() && (t[i] == 'e' || t[i] == 'E')) {
    ++i;
    if (i < t.size() && (t[i] == '+' || t[i] == '-')) ++i;
    size_t exposant = 0;
    while (i < t.size() && t[i] >= '0' && t[i] <= '9') { ++i; ++exposant; }
    if (exposant == 0) return std::nan("");
  }
  if (i != t.size()) return std::nan("");
  return std::strtod(t.c_str(), nullptr);
}


// Number.prototype.toString(radix) -- algorithme de V8 (DoubleToRadixCString).
std::u16string nombre_en_base(double d, int radix) {
  if (radix == 10 || std::isnan(d) || std::isinf(d) || d == 0) return nombre_en_texte(d);
  static constexpr char kChiffres[] = "0123456789abcdefghijklmnopqrstuvwxyz";
  // 1 100 cases de part et d'autre du point : 1 024 chiffres binaires de partie
  // entière au plus (2^1024), 1 074 de partie fractionnaire au plus.
  constexpr int kTaille = 2200;
  char buf[kTaille];
  int ent = kTaille / 2, frac = ent;
  const bool negatif = d < 0;
  if (negatif) d = -d;
  double entier = std::floor(d), fraction = d - entier;
  // ⚠️ LA CONDITION D'ARRÊT : la moitié de l'écart au double suivant -- on ne
  // produit de chiffres fractionnaires que tant qu'ils DISTINGUENT d de ses voisins.
  double delta = 0.5 * (std::nextafter(d, HUGE_VAL) - d);
  delta = std::max(std::nextafter(0.0, 1.0), delta);
  if (fraction >= delta) {
    buf[frac++] = '.';
    do {
      fraction *= radix;
      delta *= radix;
      const int chiffre = static_cast<int>(fraction);
      buf[frac++] = kChiffres[chiffre];
      fraction -= chiffre;
      // Arrondi au pair ; une retenue remonte les chiffres déjà écrits.
      if (fraction > 0.5 || (fraction == 0.5 && (chiffre & 1))) {
        if (fraction + delta > 1) {
          for (;;) {
            --frac;
            if (frac == kTaille / 2) { entier += 1; break; }   // la retenue passe le point
            const char c = buf[frac];
            const int v = c > '9' ? c - 'a' + 10 : c - '0';
            if (v + 1 < radix) { buf[frac++] = kChiffres[v + 1]; break; }
          }
          break;
        }
      }
    } while (fraction >= delta);
  }
  // Partie entière : au-delà de 2^53 les chiffres de poids faible ne sont pas
  // représentés -- des zéros, comme V8.
  while (std::ilogb(entier / radix) >= 53) { entier /= radix; buf[--ent] = '0'; }
  do {
    const double reste = std::fmod(entier, radix);
    buf[--ent] = kChiffres[static_cast<int>(reste)];
    entier = (entier - reste) / radix;
  } while (entier > 0);
  if (negatif) buf[--ent] = '-';
  return std::u16string(buf + ent, buf + frac);
}

namespace {

// LES CHIFFRES D'UN NOMBRE x > 0 fini, sans point (d) et l'exposant décimal du premier (e) :
// x = d[0].d[1]d[2]… × 10^e. `exacts` : l'expansion EXACTE du double (glibc imprime tous les chiffres
// demandés d'après la valeur binaire exacte, 767 chiffres significatifs au plus -- 800 les contiennent
// et les complètent de zéros) ; sinon les plus courts qui se relisent (std::to_chars).
struct Decimal { std::string d; int e = 0; };

Decimal decimal_de(double x, bool exacts) {
  char buf[1100];
  const char* fin;
  if (exacts) {
    fin = buf + std::snprintf(buf, sizeof buf, "%.800e", x);
  } else {
    char* p = std::to_chars(buf, buf + sizeof buf - 1, x, std::chars_format::scientific).ptr;
    *p = '\0';   // to_chars ne termine pas : atoi lit l'exposant
    fin = p;
  }
  Decimal r;
  const char* q = buf;
  for (; q < fin && *q != 'e'; ++q)
    if (*q != '.') r.d += *q;
  r.e = std::atoi(q + 1);   // « e+02 », « e-7 » : atoi lit le signe
  if (!exacts)
    while (r.d.size() > 1 && r.d.back() == '0') r.d.pop_back();
  return r;
}

// Les p premiers chiffres de x.d, arrondis au demi SUPÉRIEUR (la valeur de x.d est exacte : un chiffre
// suivant >= '5' est au moins la moitié, et exactement la moitié -> le plus grand n). Une retenue qui
// sort du premier chiffre rend "1000…" et incrémente l'exposant. PRÉCONDITION : p < x.d.size().
std::string arrondi(const Decimal& x, size_t p, int& e) {
  std::string r = x.d.substr(0, p);
  e = x.e;
  if (x.d[p] < '5') return r;
  size_t i = p;
  while (i > 0 && r[i - 1] == '9') r[--i] = '0';
  if (i == 0) {
    r.insert(r.begin(), '1');
    r.pop_back();
    ++e;
  } else {
    ++r[i - 1];
  }
  return r;
}

}  // namespace

std::u16string nombre_fixe(double x, int f) {
  if (std::fabs(x) >= 1e21) return nombre_en_texte(x);
  const bool negatif = x < 0;
  char buf[1250];
  // 21 chiffres entiers au plus, 1 074 fractionnaires au plus ; 1 100 les contiennent, zéros de fin compris.
  std::snprintf(buf, sizeof buf, "%.1100f", std::fabs(x));
  const char* point = std::strchr(buf, '.');
  std::string chiffres(buf, static_cast<size_t>(point - buf));
  const char* frac = point + 1;
  chiffres.append(frac, static_cast<size_t>(f));
  if (frac[f] >= '5') {
    size_t i = chiffres.size();
    while (i > 0 && chiffres[i - 1] == '9') chiffres[--i] = '0';
    if (i == 0) chiffres.insert(chiffres.begin(), '1');
    else ++chiffres[i - 1];
  }
  const size_t k = chiffres.size();
  if (f > 0) {
    if (k <= static_cast<size_t>(f)) chiffres.insert(0, static_cast<size_t>(f) + 1 - k, '0');
    chiffres.insert(chiffres.size() - static_cast<size_t>(f), 1, '.');
  }
  return large((negatif ? "-" : "") + chiffres);
}

std::u16string nombre_exponentiel(double x, int f) {
  const bool negatif = x < 0;
  std::string m;
  int e = 0;
  if (x == 0) {
    m = std::string(static_cast<size_t>(f < 0 ? 1 : f + 1), '0');
  } else if (f < 0) {
    const Decimal c = decimal_de(std::fabs(x), false);
    m = c.d;
    e = c.e;
  } else {
    m = arrondi(decimal_de(std::fabs(x), true), static_cast<size_t>(f) + 1, e);
  }
  std::string s = negatif ? "-" : "";
  s += m[0];
  if (m.size() > 1) s += "." + m.substr(1);
  s += e >= 0 ? "e+" : "e-";
  s += std::to_string(e >= 0 ? e : -e);
  return large(s);
}

std::u16string nombre_precision(double x, int p) {
  const bool negatif = x < 0;
  std::string m;
  int e = 0;
  if (x == 0) m = std::string(static_cast<size_t>(p), '0');
  else m = arrondi(decimal_de(std::fabs(x), true), static_cast<size_t>(p), e);
  std::string s = negatif ? "-" : "";
  if (e < -6 || e >= p) {
    s += m[0];
    if (p != 1) s += "." + m.substr(1);
    s += e >= 0 ? "e+" : "e-";
    s += std::to_string(e >= 0 ? e : -e);
  } else if (e == p - 1) {
    s += m;
  } else if (e >= 0) {
    s += m.substr(0, static_cast<size_t>(e) + 1) + "." + m.substr(static_cast<size_t>(e) + 1);
  } else {
    s += "0." + std::string(static_cast<size_t>(-(e + 1)), '0') + m;
  }
  return large(s);
}

// parseFloat : StrWhiteSpaceChar*, puis le plus long préfixe de StrDecimalLiteral (§9.3.1) :
// [+-] (Infinity | chiffres [. chiffres] [e[+-]chiffres] | . chiffres [e…]). Un « e » sans chiffres
// n'est pas consommé. La relecture est celle de strtod, exacte, sur la tranche ASCII reconnue.
double prefixe_decimal(std::u16string_view s, size_t& lu) {
  lu = 0;
  size_t i = 0;
  while (i < s.size() && est_blanc(s[i])) ++i;
  const size_t debut = i;
  const bool negatif = i < s.size() && s[i] == u'-';
  if (i < s.size() && (s[i] == u'+' || s[i] == u'-')) ++i;
  if (s.substr(i, 8) == u"Infinity") {
    lu = i + 8;
    return negatif ? -HUGE_VAL : HUGE_VAL;
  }
  auto chiffre = [&](size_t j) { return j < s.size() && s[j] >= u'0' && s[j] <= u'9'; };
  size_t entiers = 0, fraction = 0;
  while (chiffre(i)) { ++i; ++entiers; }
  if (i < s.size() && s[i] == u'.') {
    ++i;
    while (chiffre(i)) { ++i; ++fraction; }
  }
  if (entiers + fraction == 0) return std::nan("");
  if (i < s.size() && (s[i] == u'e' || s[i] == u'E')) {
    size_t j = i + 1;
    if (j < s.size() && (s[j] == u'+' || s[j] == u'-')) ++j;
    if (chiffre(j)) {
      while (chiffre(j)) ++j;
      i = j;
    }
  }
  std::string t;
  t.reserve(i - debut);
  for (size_t j = debut; j < i; ++j) t += static_cast<char>(s[j]);
  lu = i;
  return std::strtod(t.c_str(), nullptr);
}

}  // namespace sshos::web::js
