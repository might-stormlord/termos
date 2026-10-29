// src/web/js/casse.cpp -- voir casse.hpp. Les tables viennent de case_table.hpp
// (généré, triées, recherche dichotomique : aucun constructeur global).
#include "web/js/casse.hpp"

#include <algorithm>
#include <array>

#include "web/js/case_table.hpp"

namespace sshos::web::js {

namespace {

using casse_table::Expansion;
using casse_table::Plage;

template <size_t N>
constexpr bool plages_triees(const std::array<Plage, N>& t) {
  for (size_t i = 0; i < N; ++i) {
    if (t[i].debut > t[i].fin || (t[i].pas != 1 && t[i].pas != 2)) return false;
    if (i + 1 < N && t[i].fin >= t[i + 1].debut) return false;
  }
  return true;
}
template <size_t N>
constexpr bool expansions_triees(const std::array<Expansion, N>& t) {
  for (size_t i = 0; i + 1 < N; ++i) {
    if (t[i].source >= t[i + 1].source) return false;
  }
  return true;
}
static_assert(plages_triees(casse_table::kVersMajuscule), "kVersMajuscule doit etre triee");
static_assert(plages_triees(casse_table::kVersMinuscule), "kVersMinuscule doit etre triee");
static_assert(expansions_triees(casse_table::kMajusculeEtendue), "kMajusculeEtendue triee");
static_assert(expansions_triees(casse_table::kMinusculeEtendue), "kMinusculeEtendue triee");

// Le mapping simple de `u`, ou `u` lui-même.
template <size_t N>
char16_t simple(const std::array<Plage, N>& t, char16_t u) {
  // Première plage dont `fin` >= u ; elle contient u si debut <= u.
  auto it = std::lower_bound(t.begin(), t.end(), u,
                             [](const Plage& p, char16_t v) { return p.fin < v; });
  if (it == t.end() || it->debut > u) return u;
  if (it->pas == 2 && ((u - it->debut) % 2) != 0) return u;
  return static_cast<char16_t>(u + it->delta);
}

template <size_t N>
const Expansion* etendue(const std::array<Expansion, N>& t, char16_t u) {
  auto it = std::lower_bound(t.begin(), t.end(), u,
                             [](const Expansion& e, char16_t v) { return e.source < v; });
  return (it != t.end() && it->source == u) ? &*it : nullptr;
}

template <size_t NP, size_t NE>
Casse convertir(std::u16string_view s, Interrupt& in, std::u16string& out, size_t max_unites,
                const std::array<Plage, NP>& plages, const std::array<Expansion, NE>& ext) {
  out.clear();
  size_t depuis_poll = 0;
  for (char16_t u : s) {
    if (++depuis_poll == 1024) {
      depuis_poll = 0;
      in.poll();
      if (in.stopped()) return Casse::Interrompu;
    }
    if (const Expansion* e = etendue(ext, u)) {
      if (out.size() + e->n > max_unites) return Casse::TropLongue;
      out.append(e->cible, e->n);
    } else {
      if (out.size() + 1 > max_unites) return Casse::TropLongue;
      out.push_back(simple(plages, u));
    }
  }
  return Casse::Ok;
}

}  // namespace

Casse vers_majuscules(std::u16string_view s, Interrupt& in, std::u16string& out,
                      size_t max_unites) {
  return convertir(s, in, out, max_unites, casse_table::kVersMajuscule,
                   casse_table::kMajusculeEtendue);
}

Casse vers_minuscules(std::u16string_view s, Interrupt& in, std::u16string& out,
                      size_t max_unites) {
  return convertir(s, in, out, max_unites, casse_table::kVersMinuscule,
                   casse_table::kMinusculeEtendue);
}

char16_t canonicaliser(char16_t ch) {
  // SANS ALLOCATION : la machine l'appelle à chaque unité comparée sous i.
  if (ch < 128) return (ch >= u'a' && ch <= u'z') ? static_cast<char16_t>(ch - 32) : ch;
  char16_t cu;
  if (const Expansion* e = etendue(casse_table::kMajusculeEtendue, ch)) {
    if (e->n != 1) return ch;   // étape 3 : une majuscule de plusieurs unités est rejetée
    cu = e->cible[0];
  } else {
    cu = simple(casse_table::kVersMajuscule, ch);
  }
  if (cu < 128) return ch;      // étape 5 : ch >= 128 ici
  return cu;
}

}  // namespace sshos::web::js
