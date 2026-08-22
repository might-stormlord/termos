#include "web/renderer/renderer.hpp"

#include <cstdlib>
#include <string>

#include "common/paths.hpp"
#include "daemon/journal.hpp"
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
  //
  // RÉTRÉCI DE « AUCUNE SORTIE » À « AUCUNE Grid » (ruling T4-R4) : ce n'est
  // PAS un affaiblissement, parce que la raison ci-dessus ne parle QUE de
  // géométrie -- une grille sans taille connue -- et Status n'en porte
  // aucune. La propriété que ce cas défend (pas de Grid avant un Viewport)
  // reste entièrement gardée ; voir
  // web_renderer_announces_a_tab_is_alive_before_any_viewport pour ce
  // qu'un Open seul émet désormais (un Status, à bon droit).
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({ToEngine{Open{0}}}));
  CHECK(first_grid(decode_back(sortie)) == nullptr);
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
  // RÉTRÉCI DE « AUCUNE SORTIE » À « AUCUNE Grid » (ruling T4-R4), MÊME
  // RAISON QUE LE CAS PRÉCÉDENT : la garde que ce cas discrimine (une seule
  // dimension à zéro, qui échappe au garde-fou accidentel de
  // FromEngineDecoder) est une garde de GÉOMÉTRIE, propre à Grid. Un Status
  // sort bel et bien ici désormais (in_seq=0, url vide) -- ce n'est pas ce
  // que ce cas a jamais vérifié, et sa propriété réelle (pas de grille
  // structurellement valide mais vide) reste intacte.
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}},
      ToEngine{Viewport{0, 0, 20}},
  }));
  CHECK(first_grid(decode_back(sortie)) == nullptr);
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
  //
  // CE CAS-CI PORTE SUR Grid, PAS SUR Status : depuis la ronde de correction
  // 1 (T4-R2), Status voyage HORS du crédit -- voir
  // web_renderer_reports_status_even_when_no_credit_remains, qui le prouve
  // sans jamais rendre de crédit. Grid, lui, reste borné à une trame non
  // acquittée par onglet, et c'est ce crédit-là qu'il faut rendre ici.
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
  // CORRIGÉ EN RONDE DE CORRECTION 1 (T4-R2) : ce commentaire affirmait que
  // Status voyage collé à sa grille et attend donc le même crédit -- c'était
  // vrai à l'écriture, et c'est devenu faux : Status voyage maintenant HORS
  // du crédit de Grid (voir `TabState::last_status`). AUCUN CRÉDIT N'EST
  // RENDU ICI, et c'est le point : ce cas prouve que l'écho arrive quand
  // même, alors que la grille de l'ouverture a déjà tout dépensé.
  RendererCore core;
  const std::string ouverture = core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 20}}}));
  const auto msgs_ouverture = decode_back(ouverture);
  const Grid* g0 = first_grid(msgs_ouverture);
  REQUIRE(g0 != nullptr);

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
  // LA VRAIE GARDE DE L'INVARIANT « AUCUNE GRILLE NE PORTE 0 » (ronde de
  // correction 1, T4-R2) : le reste de ce cas montre que les numéros
  // CROISSENT, jamais qu'ils démarrent à 1 -- ce qui est la moitié dont
  // dépend `ack_due_ == 0` (browser.hpp) pour signifier « rien à faire ».
  // C'est cette assertion-ci, sur la toute première grille jamais composée
  // par ce `RendererCore`, qui la garde vraiment.
  REQUIRE(g0->seq != 0);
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

// AJOUTÉ EN RONDE DE CORRECTION 1 (T4-R2) : Status ne doit PAS attendre le
// crédit de Grid. `in_seq` est le seul signal de « le moteur travaille
// encore » (tâche 11) ; le faire attendre le crédit d'une grille le
// gèlerait exactement quand il sert le plus -- pendant que l'utilisateur
// tape et que rien ne s'affiche encore, faute de crédit disponible.
TEST(web_renderer_reports_status_even_when_no_credit_remains) {
  RendererCore core;
  const std::string ouverture = core.feed(request_bytes(
      {ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}, ToEngine{Navigate{0, "un"}}}));
  const auto msgs_ouverture = decode_back(ouverture);
  const Grid* g0 = first_grid(msgs_ouverture);
  REQUIRE(g0 != nullptr);
  // AUCUN CRÉDIT RENDU ICI, EXPRÈS : le crédit gratuit est déjà dépensé par
  // l'ouverture, et rien ne le restitue.
  const std::string sortie = core.feed(request_bytes({ToEngine{KeyIn{0, 42, 2, U'z', 0}}}));
  const auto msgs = decode_back(sortie);
  CHECK(first_grid(msgs) == nullptr);   // toujours aucun credit : pas de grille
  bool vu = false;
  for (const auto& m : msgs) {
    if (const Status* st = std::get_if<Status>(&m)) {
      CHECK_EQ(st->in_seq, 42u);
      vu = true;
    }
  }
  CHECK(vu);
}

// TROUVÉ PAR LA CAMPAGNE DE MUTATION DE LA RONDE DE CORRECTION 1 (M23),
// PAS DANS LE BRIEF : sans mettre à jour `last_status` après émission,
// celui-ci reste `nullopt` pour toujours, et le filtre `same_status` ne
// filtre plus rien -- chaque `feed()` réémettrait le même Status, à
// l'infini, même quand rien de pertinent n'a changé.
TEST(web_renderer_does_not_repeat_an_unchanged_status) {
  RendererCore core;
  const std::string ouverture = core.feed(request_bytes(
      {ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}, ToEngine{Navigate{0, "un"}}}));
  bool vu_ouverture = false;
  for (const auto& m : decode_back(ouverture)) {
    if (std::get_if<Status>(&m) != nullptr) vu_ouverture = true;
  }
  CHECK(vu_ouverture);

  // Un Credit pour un AUTRE onglet ne touche à rien de l'état du nôtre :
  // in_seq et url restent identiques -- aucun second Status ne doit sortir.
  const std::string rien = core.feed(request_bytes({ToEngine{Credit{99, 0}}}));
  bool vu_encore = false;
  for (const auto& m : decode_back(rien)) {
    if (std::get_if<Status>(&m) != nullptr) vu_encore = true;
  }
  CHECK(!vu_encore);
}

// TROUVÉ PAR LA CAMPAGNE DE MUTATION DE LA RONDE DE CORRECTION 1 (M19),
// PAS DANS LE BRIEF : `same_status` doit comparer `url`, pas seulement
// `in_seq` -- sinon un Navigate qui change l'URL sans qu'aucune frappe
// n'arrive entre-temps (in_seq inchangé) ne rendrait plus jamais de
// Status, et la barre d'adresse resterait périmée.
TEST(web_renderer_reports_status_when_only_the_url_changes) {
  RendererCore core;
  const std::string ouverture = core.feed(request_bytes(
      {ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}, ToEngine{Navigate{0, "un"}}}));
  const auto msgs_ouverture = decode_back(ouverture);
  bool vu = false;
  for (const auto& m : msgs_ouverture) {
    if (const Status* st = std::get_if<Status>(&m)) {
      CHECK_EQ(st->url, std::string("un"));
      vu = true;
    }
  }
  REQUIRE(vu);

  // NAVIGATE SEUL, in_seq INCHANGÉ (toujours 0) : seule l'URL bouge.
  const std::string sortie = core.feed(request_bytes({ToEngine{Navigate{0, "deux"}}}));
  bool vu2 = false;
  for (const auto& m : decode_back(sortie)) {
    if (const Status* st = std::get_if<Status>(&m)) {
      CHECK_EQ(st->url, std::string("deux"));
      vu2 = true;
    }
  }
  CHECK(vu2);
}

// RULING T4-R4 : L'ÉTAT TRACÉ PAR LA REVUE, REPRODUIT DIRECTEMENT CONTRE
// RendererCore. WebApp::attach() n'envoie JAMAIS de Viewport tout seul --
// seul on_resize() le fait, et seule la boucle de composition l'appelle
// (ruling T3-R1). Cette boucle SAUTE les fenêtres minimisées AVANT
// d'atteindre on_resize(), et WindowManager::set_mode() ne touche pas
// focused_ : si « ouvrir » puis « minimiser » sont tous deux traités avant
// le prochain render(), la fenêtre finit minimisée avec AUCUN Viewport
// jamais envoyé, mais toujours FOCALISÉE -- les frappes continuent
// d'arriver. Un moteur vivant qui échote fidèlement les gestes serait donc
// observablement silencieux si Status restait gardé par le viewport comme
// Grid : exactement la circularité que T4-R2 existait pour retirer,
// rétrécie de « privé de crédit » à « jamais peint ».
TEST(web_renderer_reports_status_from_a_focused_but_never_painted_tab) {
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}}));   // AUCUN Viewport, jamais
  uint32_t precedent = 0;
  for (int i = 0; i < 5; ++i) {
    const std::string sortie = core.feed(
        request_bytes({ToEngine{KeyIn{0, static_cast<uint32_t>(i + 1), 2, U'z', 0}}}));
    const auto msgs = decode_back(sortie);
    // JAMAIS DE GRILLE : la garde de géométrie de Grid, elle, reste entière.
    CHECK(first_grid(msgs) == nullptr);
    bool vu = false;
    for (const auto& m : msgs) {
      if (const Status* st = std::get_if<Status>(&m)) {
        CHECK(st->in_seq > precedent);
        precedent = st->in_seq;
        vu = true;
      }
    }
    CHECK(vu);
  }
}

// ÉPINGLE CE QU'UN Open SANS Viewport ÉMET : exactement UN Status (le tout
// premier, puisqu'il diffère de « aucun précédent »), in_seq et url à leur
// valeur de naissance -- et rien de plus au feed() suivant si rien n'a
// changé. C'est une annonce utile (l'App apprend tout de suite que
// l'onglet est vivant), pas une inondation : le filtre `same_status`
// borne toujours l'émission au changement, avec ou sans viewport connu.
TEST(web_renderer_announces_a_tab_is_alive_before_any_viewport) {
  RendererCore core;
  const auto msgs = decode_back(core.feed(request_bytes({ToEngine{Open{0}}})));
  CHECK(first_grid(msgs) == nullptr);
  int n = 0;
  for (const auto& m : msgs) {
    if (const Status* st = std::get_if<Status>(&m)) {
      CHECK_EQ(st->in_seq, 0u);
      CHECK_EQ(st->url, std::string());
      ++n;
    }
  }
  CHECK_EQ(n, 1);

  // RIEN DE NEUF : un feed() sans aucun message ne doit rien réémettre.
  const auto rien = decode_back(core.feed(std::string_view()));
  CHECK(rien.empty());
}

// LE JOURNAL DU MOTEUR (tâche 5, §7) : même convention que
// daemon_journal_path() (voir test_journal.cpp,
// the_journal_lives_beside_the_update_state), mais sur son propre fichier --
// web-journal.log, pas journal.log -- pour que la mort du démon et celle du
// moteur ne s'écrivent jamais dans le même journal (§7 : « un journal tenu
// par le survivant ne peut pas raconter la mort de l'autre »).
TEST(web_renderer_journal_path_lives_beside_the_daemon_journal) {
  const char* avant = std::getenv("XDG_DATA_HOME");
  const std::string sauve = avant != nullptr ? avant : "";
  ::setenv("XDG_DATA_HOME", "/tmp/sshos-essai-web-journal", 1);

  CHECK_EQ(sshos::user_data_dir(), std::string("/tmp/sshos-essai-web-journal/termos"));
  CHECK_EQ(web_journal_path(),
           std::string("/tmp/sshos-essai-web-journal/termos/web-journal.log"));
  CHECK(web_journal_path() != sshos::daemon_journal_path());

  if (avant != nullptr) {
    ::setenv("XDG_DATA_HOME", sauve.c_str(), 1);
  } else {
    ::unsetenv("XDG_DATA_HOME");
  }
}
