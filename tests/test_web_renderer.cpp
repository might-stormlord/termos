#include "web/renderer/renderer.hpp"

#include <string>

#include "harness.hpp"
#include "web/wire/wire.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

// Rejoue la sortie du moteur en messages, comme le ferait le démon.
std::vector<FromEngine> decode_back(const std::string& octets) {
  FromEngineDecoder d;
  d.feed(octets);
  std::vector<FromEngine> out;
  while (const auto m = d.next()) out.push_back(*m);
  return out;
}

const Grid* first_grid(const std::vector<FromEngine>& v) {
  for (const auto& m : v) {
    if (const Grid* g = std::get_if<Grid>(&m)) return g;
  }
  return nullptr;
}

// Le texte d'une rangée de la grille, plages développées.
std::string row_text(const Grid& g, uint16_t y) {
  std::string out;
  for (const WireRow& row : g.rows_data) {
    if (row.y != y) continue;
    for (const WireRun& run : row.runs) {
      for (uint16_t k = 0; k < run.count; ++k) {
        out += (run.ch < 0x80) ? static_cast<char>(run.ch) : '?';
      }
    }
  }
  return out;
}

std::string request_bytes(std::initializer_list<ToEngine> msgs) {
  std::string fil;
  for (const ToEngine& m : msgs) fil += encode(m);
  return fil;
}

}  // namespace

TEST(web_renderer_says_nothing_until_it_has_a_viewport) {
  // UNE GRILLE DE ZÉRO PAR ZÉRO N'EST PAS UNE GRILLE. Émettre avant de savoir
  // la taille ferait peindre à l'App une page qui n'a jamais existé.
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({ToEngine{Open{0}}}));
  CHECK(decode_back(sortie).empty());
  CHECK(!core.failed());
}

// TROUVÉ EN CONSTATANT LE ROUGE DE CE JALON, PAS DANS LE PLAN : le cas
// précédent (Open seul, cols ET rows à zéro) ne discrimine pas vraiment la
// garde de compose() -- il est masqué par un contrôle SANS RAPPORT de
// FromEngineDecoder (`nrows > g.rows`), qui rejette déjà toute rangée dès
// que `rows` vaut zéro, quel que soit `cols`. Retirer la garde et rejouer ce
// cas précis ne fait donc échouer AUCUN des huit cas d'origine -- vérifié.
// Un viewport asymétrique (une seule dimension à zéro) échappe à ce garde-
// fou accidentel et prouve, lui, que la garde sert : sans elle, une grille
// vide mais STRUCTURELLEMENT VALIDE (quatre rangées de zéro cellule chacune)
// sort quand même. C'est ce cas-ci qui donne le rouge que l'étape 5 bis
// annonce.
TEST(web_renderer_says_nothing_for_a_one_sided_zero_viewport) {
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}},
      ToEngine{Viewport{0, 0, 20}},
  }));
  CHECK(decode_back(sortie).empty());
  CHECK(!core.failed());
}

TEST(web_renderer_paints_the_url_it_was_given) {
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}},
      ToEngine{Viewport{0, 60, 20}},
      ToEngine{Navigate{0, "file:///etc/os-release"}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 1).find("file:///etc/os-release") != std::string::npos);
}

TEST(web_renderer_echoes_the_keystrokes_it_receives) {
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 20}}}));
  const std::string sortie = core.feed(request_bytes({
      ToEngine{KeyIn{0, 1, 2, U'o', 0}},
      ToEngine{KeyIn{0, 2, 2, U'k', 0}},
  }));
  // LIÉ À UN NOM AVANT L'APPEL : decode_back(sortie) rend un vecteur
  // TEMPORAIRE, et first_grid() en rendrait un pointeur qui pendrait dès la
  // fin de l'expression complète (le temporaire est détruit juste après),
  // exactement le use-after-free que confirme ASan si on écrit
  // `first_grid(decode_back(sortie))` en une seule expression. Corrigé ici
  // comme dans web_renderer_paints_the_url_it_was_given, le seul des huit cas
  // de ce fichier qui prenait déjà ce détour.
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 3).find("frappes : ok") != std::string::npos);
}

TEST(web_renderer_echoes_the_input_sequence_back_in_its_status) {
  // L'ÉCHO DE `in_seq` EST LE SEUL DISCRIMINANT entre « le moteur travaille »
  // -- son droit -- et « le moteur ne répond plus aux gestes ». Sans lui, la
  // bande d'attente de la tâche 11 n'a aucun moyen de se déclencher, et une
  // absence de trame pendant dix secondes serait indiscernable d'un blocage.
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 20}}}));
  const std::string sortie = core.feed(request_bytes({ToEngine{KeyIn{0, 77, 2, U'a', 0}}}));
  bool vu = false;
  for (const auto& m : decode_back(sortie)) {
    if (const Status* st = std::get_if<Status>(&m)) {
      CHECK_EQ(st->in_seq, 77u);
      vu = true;
    }
  }
  CHECK(vu);
}

TEST(web_renderer_sequence_numbers_never_repeat) {
  // Le crédit (tâche 4) acquitte PAR NUMÉRO. Deux grilles portant le même
  // numéro rendraient l'acquittement ambigu, et le moteur pourrait rester
  // bloqué sur un crédit déjà consommé.
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));
  uint32_t precedent = 0;
  for (int i = 0; i < 5; ++i) {
    const std::string sortie =
        core.feed(request_bytes({ToEngine{KeyIn{0, static_cast<uint32_t>(i + 1), 2, U'x', 0}}}));
    const auto msgs = decode_back(sortie);  // nommé : voir le commentaire du cas précédent
    const Grid* g = first_grid(msgs);
    REQUIRE(g != nullptr);
    CHECK(g->seq > precedent);
    precedent = g->seq;
  }
}

TEST(web_renderer_emits_full_rows_so_the_app_never_guesses) {
  // UNE GRILLE COMPLÈTE, pas une rangée courte. Le §6.3 transporte une grille
  // pleine précisément pour qu'aucun état ne soit à garder synchronisé des
  // deux côtés d'une frontière faillible.
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 37, 12}}, ToEngine{Navigate{0, "x"}},
  }));
  const auto msgs = decode_back(sortie);  // nommé : voir le commentaire plus haut
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  REQUIRE(!g->rows_data.empty());
  for (const WireRow& row : g->rows_data) {
    uint32_t largeur = 0;
    for (const WireRun& run : row.runs) largeur += run.count;
    CHECK_EQ(largeur, 37u);
  }
}

TEST(web_renderer_fails_on_a_message_it_does_not_know) {
  // LE DÉMON AUSSI PEUT ÊTRE LE MAUVAIS PROCESSUS. La règle est symétrique :
  // le moteur est toujours le même binaire que son démon, donc un tag inconnu
  // dans CE sens veut dire la même chose que dans l'autre.
  RendererCore core;
  std::string faux;
  faux += static_cast<char>(0xEE);          // tag inconnu
  faux += std::string(4, '\0');             // longueur nulle
  (void)core.feed(faux);
  CHECK(core.failed());
}

TEST(web_renderer_forgets_a_closed_tab) {
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));
  REQUIRE_EQ(core.tabs_for_tests().size(), static_cast<size_t>(1));
  (void)core.feed(request_bytes({ToEngine{Close{0}}}));
  CHECK(core.tabs_for_tests().empty());
}

// TROUVÉS PAR LA CAMPAGNE DE MUTATION DE CETTE TÂCHE, PAS DANS LE PLAN : les
// quatre cas qui suivent, chacun aux FRONTIÈRES EXACTES de compose() -- voir
// task-3-report.md pour la correspondance avec les survivantes.

TEST(web_renderer_shows_the_url_row_at_exactly_two_rows) {
  // La rangée d'URL n'apparaît qu'à `rows > 1` : à deux rangées pile, elle
  // doit déjà être là.
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 2}}, ToEngine{Navigate{0, "u"}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 1).find("u") != std::string::npos);
}

TEST(web_renderer_shows_the_keystroke_row_at_exactly_four_rows) {
  // La rangée d'écho n'apparaît qu'à `rows > 3` : à quatre rangées pile,
  // elle doit déjà être là.
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 4}}}));
  const std::string sortie = core.feed(request_bytes({ToEngine{KeyIn{0, 1, 2, U'z', 0}}}));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 3).find("frappes : z") != std::string::npos);
}

TEST(web_renderer_shows_the_viewport_size_at_exactly_six_rows) {
  // La rangée de taille n'apparaît qu'à `rows > 5` : à six rangées pile,
  // elle doit déjà être là, avec les vraies dimensions (pas "0 x 0").
  RendererCore core;
  const std::string sortie =
      core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 42, 6}}}));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 5).find("42 x 6") != std::string::npos);
}

TEST(web_renderer_does_not_echo_a_del_character) {
  // L'ÉCHO SE BORNE AUX IMPRIMABLES ASCII, `< 0x7F` compris : DEL (0x7F) ne
  // doit pas s'insérer entre "frappes : " et la frappe suivante.
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));
  const std::string sortie = core.feed(request_bytes({
      ToEngine{KeyIn{0, 1, 2, 0x7F, 0}},
      ToEngine{KeyIn{0, 2, 2, U'y', 0}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 3).find("frappes : y") != std::string::npos);
}
