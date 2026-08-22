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
  // DEPUIS LA TÂCHE 4, L'OUVERTURE (Open+Viewport) CONSOMME DÉJÀ LE CRÉDIT
  // GRATUIT -- elle compose et émet sa propre grille dès que la taille est
  // connue (voir web_renderer_shows_the_viewport_size_at_exactly_six_rows,
  // qui le prouve indépendamment). Le rendre ici avant les frappes est donc
  // nécessaire, pas cosmétique : sans ce crédit rendu, la grille des frappes
  // ne sortirait jamais, et le cas resterait rouge pour une raison étrangère
  // à ce qu'il vérifie (l'écho des frappes, pas le crédit).
  RendererCore core;
  const std::string ouverture = core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 20}}}));
  const auto msgs_ouverture = decode_back(ouverture);
  const Grid* g0 = first_grid(msgs_ouverture);
  REQUIRE(g0 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g0->seq}}}));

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
  //
  // MÊME GARDE QU'AU CAS PRÉCÉDENT : Status voyage COLLÉ à sa grille (même
  // ligne d'émission dans RendererCore::feed()), donc il attend le même
  // crédit qu'elle. Le rendre ici est donc nécessaire pour voir le Status
  // du KeyIn, pas seulement celui -- déjà consommé -- de l'ouverture.
  RendererCore core;
  const std::string ouverture = core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 20}}}));
  const auto msgs_ouverture = decode_back(ouverture);
  const Grid* g0 = first_grid(msgs_ouverture);
  REQUIRE(g0 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g0->seq}}}));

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
  //
  // CHAQUE TOUR REND LE CRÉDIT DE LA GRILLE PRÉCÉDENTE avant la frappe
  // suivante : au plus une grille non acquittée par onglet (tâche 4), donc
  // sans ce rendu, seule la toute première grille sortirait jamais.
  RendererCore core;
  const std::string ouverture = core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));
  const auto msgs_ouverture = decode_back(ouverture);
  const Grid* g0 = first_grid(msgs_ouverture);
  REQUIRE(g0 != nullptr);
  uint32_t precedent = g0->seq;
  uint32_t a_crediter = g0->seq;
  for (int i = 0; i < 5; ++i) {
    (void)core.feed(request_bytes({ToEngine{Credit{0, a_crediter}}}));
    const std::string sortie =
        core.feed(request_bytes({ToEngine{KeyIn{0, static_cast<uint32_t>(i + 1), 2, U'x', 0}}}));
    const auto msgs = decode_back(sortie);  // nommé : voir le commentaire du cas précédent
    const Grid* g = first_grid(msgs);
    REQUIRE(g != nullptr);
    CHECK(g->seq > precedent);
    precedent = g->seq;
    a_crediter = g->seq;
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
  //
  // L'OUVERTURE CONSOMME LE CRÉDIT GRATUIT (tâche 4) : la rendre avant la
  // frappe, sans quoi la grille de la frappe ne sortirait jamais.
  RendererCore core;
  const std::string ouverture = core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 4}}}));
  const auto msgs_ouverture = decode_back(ouverture);
  const Grid* g0 = first_grid(msgs_ouverture);
  REQUIRE(g0 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g0->seq}}}));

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
  //
  // L'OUVERTURE CONSOMME LE CRÉDIT GRATUIT (tâche 4) : la rendre avant les
  // frappes, sans quoi leur grille ne sortirait jamais.
  RendererCore core;
  const std::string ouverture = core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));
  const auto msgs_ouverture = decode_back(ouverture);
  const Grid* g0 = first_grid(msgs_ouverture);
  REQUIRE(g0 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g0->seq}}}));

  const std::string sortie = core.feed(request_bytes({
      ToEngine{KeyIn{0, 1, 2, 0x7F, 0}},
      ToEngine{KeyIn{0, 2, 2, U'y', 0}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 3).find("frappes : y") != std::string::npos);
}

TEST(web_renderer_holds_its_grid_until_the_credit_comes_back) {
  // LA PREMIÈRE EST GRATUITE, les suivantes se paient. Sans cette garde, un
  // moteur qui repeint plus vite que le lien SSH n'absorbe fait déborder
  // l'OutQueue du CLIENT -- 1 Mo -- et un débordement Dirty ferme la session.
  //
  // OUVERTURE ET NAVIGATE DANS LE MÊME feed() : Open+Viewport composent et
  // émettent déjà tout seuls dès que la taille est connue (voir
  // web_renderer_shows_the_viewport_size_at_exactly_six_rows), donc les
  // séparer consommerait la grille GRATUITE sur une réponse jetée -- avant
  // même que "un" soit envoyé -- et fausserait ce cas précis, qui vérifie
  // JUSTEMENT ce qui se passe autour de cette première grille.
  RendererCore core;
  const std::string a = core.feed(request_bytes(
      {ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}, ToEngine{Navigate{0, "un"}}}));
  // NOMMÉ AVANT DÉRÉFÉRENCEMENT : voir le commentaire de
  // web_renderer_paints_the_url_it_was_given plus haut dans ce fichier --
  // decode_back(a) rend un vecteur TEMPORAIRE, et le déréférencer après la
  // fin de cette instruction (g1->seq, plus bas) serait un
  // use-after-free (ASan le confirme). Le nommer garde le vecteur en vie
  // jusqu'à la fin de la fonction.
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  const uint32_t seq1 = g1->seq;

  const std::string b = core.feed(request_bytes({ToEngine{Navigate{0, "two_labels"}}}));
  CHECK(first_grid(decode_back(b)) == nullptr);   // pas de crédit : rien ne sort

  const std::string c = core.feed(request_bytes({ToEngine{Credit{0, seq1}}}));
  const auto msgs_c = decode_back(c);
  const Grid* g2 = first_grid(msgs_c);
  REQUIRE(g2 != nullptr);
  // SUPERSÉDÉE, JAMAIS PERDUE : c'est « two_labels » qui arrive, pas « un » à
  // nouveau, et surtout pas les deux à la suite.
  CHECK(row_text(*g2, 1).find("two_labels") != std::string::npos);
}

TEST(web_renderer_keeps_composing_while_a_window_is_minimised) {
  // LE PIÈGE DU MINIMISÉ. refresh_ms() n'est honoré que pour les fenêtres
  // VISIBLES : une fenêtre réduite ne rend plus aucun crédit. Un moteur qui
  // ARRÊTERAIT de composer resterait bloqué à vie, et rouvrirait la fenêtre
  // sur l'état d'il y a une heure. Il compose donc quand même, et n'émet que
  // la dernière.
  // OUVERTURE ET NAVIGATE DANS LE MÊME feed() : même raison que le cas
  // précédent -- Open+Viewport composent et émettent déjà tout seuls, donc
  // les séparer jetterait la grille GRATUITE avant tout Navigate.
  RendererCore core;
  const std::string a = core.feed(
      request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}, ToEngine{Navigate{0, "a"}}}));
  const auto msgs_a = decode_back(a);   // même garde qu'au cas précédent
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  const uint32_t seq1 = g1->seq;

  for (int i = 0; i < 50; ++i) {
    const std::string rien = core.feed(request_bytes({ToEngine{KeyIn{0, static_cast<uint32_t>(i + 1), 2, U'z', 0}}}));
    REQUIRE(first_grid(decode_back(rien)) == nullptr);
  }

  const std::string c = core.feed(request_bytes({ToEngine{Credit{0, seq1}}}));
  const auto msgs_c = decode_back(c);
  const Grid* g2 = first_grid(msgs_c);
  REQUIRE(g2 != nullptr);
  // Cinquante frappes, UNE seule grille, et elle porte les cinquante.
  CHECK(row_text(*g2, 3).find("zzz") != std::string::npos);
}

TEST(web_renderer_ignores_a_credit_for_a_sequence_it_never_sent) {
  // UN CRÉDIT DU FUTUR NE DÉBLOQUE RIEN. Sinon un démon confus -- ou un bogue
  // d'acquittement -- redonnerait au moteur le droit d'émettre en boucle,
  // c'est-à-dire exactement ce que ce mécanisme existe pour empêcher.
  // OUVERTURE ET NAVIGATE DANS LE MÊME feed() : même raison que les deux cas
  // précédents.
  RendererCore core;
  const std::string a = core.feed(
      request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}, ToEngine{Navigate{0, "a"}}}));
  const auto msgs_a = decode_back(a);   // même garde qu'aux deux cas précédents
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Navigate{0, "b"}}}));
  const std::string rien = core.feed(request_bytes({ToEngine{Credit{0, g1->seq + 999}}}));
  CHECK(first_grid(decode_back(rien)) == nullptr);
}

// TROUVÉ PAR LA CAMPAGNE DE MUTATION DE CETTE TÂCHE (M1), PAS DANS LE PLAN :
// aucun cas ci-dessus n'envoie jamais un Credit pour un onglet que
// tabs_.find() ne trouve pas -- kTab (0) est toujours ouvert avant. Retirer
// la garde `if (it == tabs_.end()) return;` de la branche Credit de
// RendererCore::feed() survit donc à toute la suite filtrée : le
// déréférencement d'un itérateur tabs_.end() (comportement indéfini) n'est
// simplement jamais exercé.
TEST(web_renderer_ignores_a_credit_for_a_tab_it_never_opened) {
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));
  // L'onglet 99 n'a jamais été ouvert : tabs_.find(99) rend tabs_.end().
  const std::string rien = core.feed(request_bytes({ToEngine{Credit{99, 0}}}));
  CHECK(!core.failed());
  CHECK(first_grid(decode_back(rien)) == nullptr);
  // AUCUN ONGLET FANTÔME N'A ÉTÉ CRÉÉ : tabs_[m.tab] créerait une entrée par
  // défaut si la branche utilisait l'opérateur [] au lieu de find() -- ce
  // n'est pas le cas ici, mais c'est le genre de dérive qu'un test à
  // vecteurs devrait aussi pouvoir voir.
  CHECK_EQ(core.tabs_for_tests().size(), static_cast<size_t>(1));
}
