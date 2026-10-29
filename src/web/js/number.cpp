// src/web/js/number.cpp -- LES CONVERSIONS NOMBRE <-> TEXTE (§6.4 de la spec).
// Corps déplacés de vm.cpp (phase A) SANS changement, plus nombre_en_base.
#include "web/js/number.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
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

}  // namespace sshos::web::js
