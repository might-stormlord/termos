#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/html_page.hpp"
#include "web/html/parser.hpp"
#include "web/text/decoder.hpp"

using namespace sshos::web;

namespace {

struct Mesure { double total_ms = 0.0; double pire_intervalle_ms = 0.0; };

// LA BOUCLE DE §7.6, ISOLÉE DE LA PEINTURE. kFeedSlice borne une FRONTIÈRE DE
// REPRISE de l'ANALYSE : y mêler ReadingModeBuilder::rebuild() mesurerait deux
// grandeurs à la fois -- l'erreur exacte que mesure_bande_passante.py a déjà
// commise une fois (« 7 649 o / 3 600 cellules », deux grandeurs différentes).
Mesure une_passe(const std::string& src, size_t tranche) {
  using horloge = std::chrono::steady_clock;
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  text::Decoder dec(text::Encoding::Utf8);
  horloge::time_point precedent = horloge::now();
  double pire = 0.0;
  // LA SOURCE EST CONSULTÉE UN PASSAGE SUR kPollInterval (256) : l'écart entre
  // deux appels de cette lambda EST « le pire intervalle entre deux
  // consultations d'Interrupt », y compris le temps passé hors du tokeniseur
  // (decode, append, Mutation).
  Interrupt in([&]() {
    const horloge::time_point m = horloge::now();
    const double dt = std::chrono::duration<double, std::milli>(m - precedent).count();
    if (dt > pire) pire = dt;
    precedent = m;
    return false;
  });
  const size_t pas = tranche == 0 ? src.size() : tranche;
  size_t fed = 0;
  bool fini = false;
  const horloge::time_point debut = horloge::now();
  // ⚠️ QUATRE CAS DEPUIS LA TÂCHE 9 (`AwaitingScript` s'ajoute) : `-Wswitch
  // -Werror` REFUSAIT de compiler ce switch tant qu'elle ne l'avait pas
  // complété -- c'est le mécanisme qui a garanti qu'elle n'oublierait pas ce
  // fichier. Aucune des quatre formes de document mesurées ne porte de
  // `<script>`, donc la branche est écrite mais jamais empruntée ici, et la
  // mesure de kFeedSlice ne change pas de sens.
  while (!fini) {
    switch (p.pump(in)) {
      case html::ParseStatus::Done: fini = true; break;
      case html::ParseStatus::Interrupted: fini = true; break;
      case html::ParseStatus::AwaitingScript: p.resume_after_script(); break;
      case html::ParseStatus::NeedInput:
        if (fed >= src.size()) {
          p.append(dec.finish());
          p.close();
        } else {
          const size_t n = std::min(pas, src.size() - fed);
          p.append(dec.decode(std::string_view(src).substr(fed, n)));
          fed += n;
        }
        break;
    }
  }
  Mesure m;
  m.total_ms = std::chrono::duration<double, std::milli>(horloge::now() - debut).count();
  m.pire_intervalle_ms = pire;
  return m;
}

// LES QUATRE FORMES, ET ELLES NE SONT PAS DÉCORATIVES : chacune stresse une
// famille d'états différente, et le pire intervalle ne vient pas de la même
// dans les quatre.
std::vector<std::pair<const char*, std::string>> formes(size_t cible) {
  std::vector<std::pair<const char*, std::string>> f;
  std::string prose;
  while (prose.size() < cible) {
    prose += "<p>Une ligne de prose accentu&eacute;e, r&eacute;p&eacute;t&eacute;e.</p>\n";
  }
  f.emplace_back("prose + entites", prose);
  f.emplace_back("un seul <style> (RAWTEXT, aucun jeton)",
                 "<style>" + std::string(cible, 'z') + "</style>");
  std::string attributs = "<div";
  while (attributs.size() < cible) attributs += " attribut-assez-long=\"une valeur assez longue\"";
  f.emplace_back("une balise a milliers d'attributs", attributs + ">x</div>");
  f.emplace_back("un seul commentaire (aucun jeton)",
                 "<!--" + std::string(cible, 'c') + "-->");
  return f;
}

}  // namespace

TEST(web_html_feedslice_holds_the_hundred_millisecond_budget) {
  // LE GARDE-FOU PERMANENT, RAPIDE : à la valeur de production, sur la forme
  // la plus défavorable, le pire intervalle entre deux consultations
  // d'Interrupt reste très en dessous des 100 ms du §14.3.
  // ⚠️ C'EST LE SEUL CAS DE CETTE TÂCHE QUI MESURE UNE HORLOGE. Marge
  // généreuse, et S'IL DEVIENT INSTABLE, LE RELANCER AVANT DE CREUSER : la
  // machine compile et fait tourner des conteneurs en parallèle.
  const std::string doc = "<style>" + std::string(256u * 1024u, 'z') + "</style>";
  const Mesure m = une_passe(doc, HtmlPage::kFeedSlice);
  std::fprintf(stderr, "  [kFeedSlice=%zu] total %.1f ms, pire intervalle %.1f ms\n",
               HtmlPage::kFeedSlice, m.total_ms, m.pire_intervalle_ms);
  CHECK(m.pire_intervalle_ms < 100.0);
}

TEST(web_html_feedslice_measurement_protocol) {
  // LE PROTOCOLE DE kMaxFileBytes, TRANSPOSÉ : dix passes, quatre formes,
  // MINIMUM ET MAXIMUM RAPPORTÉS SÉPARÉMENT, plus le pire intervalle entre
  // deux consultations d'Interrupt. Un budget se juge sur le MAXIMUM.
  // ⚠️ IL NE TOURNE QUE SUR DEMANDE : dix passes sur quatre formes de 1 Mio
  // pour six valeurs de tranche est une mesure, pas une suite de tests.
  //   TERMOS_MESURE_FEEDSLICE=1 ./build-release/termos_tests web_html_feedslice_measurement
  if (::getenv("TERMOS_MESURE_FEEDSLICE") == nullptr) {
    std::fprintf(stderr, "  [mesure] non demandee (TERMOS_MESURE_FEEDSLICE=1 pour la lancer)\n");
    return;
  }
  const size_t kPasses = 10;
  const size_t kTranches[] = {128, 256, 512, 1024, 4096, 0 /* un bloc */};
  std::fprintf(stderr,
               "  forme                                     tranche   total ms      "
               "pire intervalle ms\n");
  for (const auto& [nom, doc] : formes(1u << 20)) {
    for (const size_t t : kTranches) {
      double tmin = 1e18, tmax = 0, imin = 1e18, imax = 0;
      for (size_t p = 0; p < kPasses; ++p) {
        const Mesure m = une_passe(doc, t);
        tmin = std::min(tmin, m.total_ms); tmax = std::max(tmax, m.total_ms);
        imin = std::min(imin, m.pire_intervalle_ms);
        imax = std::max(imax, m.pire_intervalle_ms);
      }
      std::fprintf(stderr, "  %-40s %7zu  %6.1f-%6.1f   %6.2f-%6.2f\n", nom,
                   t, tmin, tmax, imin, imax);
    }
  }
  // AUCUNE ASSERTION ICI, ET C'EST VOULU : ce cas MESURE, il ne juge pas. Le
  // jugement est écrit dans le rapport de tâche et dans le commentaire de
  // kFeedSlice, à la main, par qui a lu le tableau.
}
