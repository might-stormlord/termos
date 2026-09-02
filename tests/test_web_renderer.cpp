#include "web/renderer/renderer.hpp"

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <string>
#include <vector>

#include "common/paths.hpp"
#include "daemon/journal.hpp"
#include "harness.hpp"
#include "input/events.hpp"
#include "web/engine/page.hpp"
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

// COMPTE LES layout() RÉELS D'UN ONGLET, EN PASSANT PAR LA VRAIE Page --
// PAS PAR UN ACCESSEUR _for_tests DÉDIÉ SUR RendererCore : `TabState::page`
// porte l'interface `Page`, et `layout_count_for_tests()` n'existe que sur
// `PlainTextPage`. Le static_cast est sûr ici, et seulement ici : au J1, le
// SEUL type concret que RendererCore construit derrière `Page` est
// `PlainTextPage` (voir la branche Navigate de RendererCore::run()) --
// le document HTML du J4 introduira un second type, et ce cast-là devra
// alors redevenir un dynamic_cast ou disparaître.
uint32_t layout_count(const RendererCore& core, TabId tab) {
  const auto it = core.tabs_for_tests().find(tab);
  if (it == core.tabs_for_tests().end() || !it->second.page) return 0;
  return static_cast<const PlainTextPage&>(*it->second.page).layout_count_for_tests();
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

// LE CRITÈRE N° 2 DU §14.5, ENFIN ATTEIGNABLE (tâche 9 bis) : compose() ne
// peint plus la STUB de la tâche 3 (bannière, URL en clair, écho des
// frappes) -- il charge, met en page et peint le VRAI contenu du fichier.
TEST(web_renderer_paints_the_contents_of_a_local_file) {
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}},
      ToEngine{Viewport{0, 60, 20}},
      ToEngine{Navigate{0, "file:///etc/os-release"}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  // /etc/os-release porte NAME= sur toute distribution Linux standard --
  // present ici pour prouver que c'est le CONTENU du fichier qui est peint,
  // pas son URL (ce que l'ancien bouchon de la tâche 3 peignait à la
  // rangée 1).
  bool trouve = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    if (row_text(*g, y).find("NAME=") != std::string::npos) { trouve = true; break; }
  }
  CHECK(trouve);
}

// DÉFAUT N° 10 DU §9 BIS DE REPRISE.md, CORRIGÉ ICI (revue de la tâche 9) :
// aucun test, avant celui-ci, ne construisait une Request via le VRAI
// parse_url() -- chaque cas de test_web_loader.cpp fabrique son Url à la
// main. Le contrat « parse_url produit un chemin percent-encodé » / «
// load_file le décode » n'avait donc jamais été exercé de bout en bout.
// Un nom de fichier avec une ESPACE force parse_url() à produire un « %20 »
// réel, que load_file() doit décoder pour retrouver le fichier.
TEST(web_renderer_navigates_through_a_percent_encoded_path_to_a_real_file) {
  const std::string chemin = "/var/tmp/termos_9bis fichier avec espace.txt";
  const std::string contenu = "bonjour depuis un fichier dont le nom contient une espace\n";

  const int fd = ::open(chemin.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
  REQUIRE(fd >= 0);
  const ssize_t ecrit = ::write(fd, contenu.data(), contenu.size());
  (void)ecrit;
  ::close(fd);
  struct UnlinkGuard {
    std::string p;
    ~UnlinkGuard() { ::unlink(p.c_str()); }
  } guard{chemin};

  RendererCore core;
  // LA CHAÎNE TAPÉE PORTE UNE ESPACE LITTÉRALE, PAS UN « %20 » DÉJÀ ÉCRIT À
  // LA MAIN : c'est parse_url() qui doit la percent-encoder (comme le
  // ferait un utilisateur tapant une vraie URL), et load_file() qui doit la
  // décoder pour ouvrir le VRAI chemin sur disque.
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}},
      ToEngine{Viewport{0, 80, 10}},
      ToEngine{Navigate{0, "file://" + chemin}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  bool trouve = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    if (row_text(*g, y).find("bonjour depuis un fichier") != std::string::npos) {
      trouve = true;
      break;
    }
  }
  CHECK(trouve);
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


TEST(web_renderer_holds_its_grid_until_the_credit_comes_back) {
  // LA PREMIÈRE EST GRATUITE, les suivantes se paient. Sans cette garde, un
  // moteur qui repeint plus vite que le lien SSH n'absorbe fait déborder
  // l'OutQueue du CLIENT -- 1 Mo -- et un débordement Dirty ferme la session.
  //
  // OUVERTURE ET NAVIGATE DANS LE MÊME feed() : Open+Viewport composent et
  // émettent déjà tout seuls dès que la taille est connue, donc les séparer
  // consommerait la grille GRATUITE sur une réponse jetée -- avant même que
  // "un" soit envoyé -- et fausserait ce cas précis, qui vérifie JUSTEMENT
  // ce qui se passe autour de cette première grille.
  //
  // « un » ET « two_labels » NE SONT PAS DES URL VALIDES (aucun schéma,
  // aucune base) : depuis la tâche 9 bis, parse_url() échoue sur les deux,
  // et chacune devient une page d'erreur qui NOMME l'entrée fautive --
  // exactement ce qui permet à ce cas de vérifier, comme avant, que c'est
  // la SECONDE qui gagne, jamais la première ni les deux empilées.
  RendererCore core;
  const std::string a = core.feed(request_bytes(
      {ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}, ToEngine{Navigate{0, "un"}}}));
  // NOMMÉ AVANT DÉRÉFÉRENCEMENT : decode_back(a) rend un vecteur TEMPORAIRE,
  // et le déréférencer après la fin de cette instruction (g1->seq, plus
  // bas) serait un use-after-free (ASan le confirme). Le nommer garde le
  // vecteur en vie jusqu'à la fin de la fonction.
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
  // SUPERSÉDÉE, JAMAIS PERDUE : c'est l'erreur nommant « two_labels » qui
  // arrive, pas celle de « un » à nouveau, et surtout pas les deux à la
  // suite.
  bool trouve = false;
  for (uint16_t y = 0; y < g2->rows; ++y) {
    if (row_text(*g2, y).find("two_labels") != std::string::npos) { trouve = true; break; }
  }
  CHECK(trouve);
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
  const std::string a = core.feed(request_bytes(
      {ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}},
       ToEngine{Navigate{0, "data:text/plain,minimisee mais toujours composee"}}}));
  const auto msgs_a = decode_back(a);   // même garde qu'au cas précédent
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  const uint32_t seq1 = g1->seq;

  // Cinquante frappes ORDINAIRES (ni PgUp ni PgDn, donc aucun défilement) :
  // chacune marque `dirty`, donc chacune recompose -- mais sans crédit,
  // AUCUNE ne sort.
  for (int i = 0; i < 50; ++i) {
    const std::string rien = core.feed(request_bytes({ToEngine{KeyIn{0, static_cast<uint32_t>(i + 1), 2, U'z', 0}}}));
    REQUIRE(first_grid(decode_back(rien)) == nullptr);
  }

  const std::string c = core.feed(request_bytes({ToEngine{Credit{0, seq1}}}));
  const auto msgs_c = decode_back(c);
  const Grid* g2 = first_grid(msgs_c);
  REQUIRE(g2 != nullptr);
  // Cinquante frappes, UNE seule grille -- et son contenu est TOUJOURS
  // exact : composer sans relâche pendant que la fenêtre est minimisée n'a
  // corrompu ni la page ni le défilement.
  bool trouve = false;
  for (uint16_t y = 0; y < g2->rows; ++y) {
    if (row_text(*g2, y).find("minimisee mais toujours composee") != std::string::npos) {
      trouve = true;
      break;
    }
  }
  CHECK(trouve);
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

// ----------------------------------------------------------------------
// TÂCHE 9 BIS : LE MOTEUR CHARGE, MET EN PAGE ET PEINT POUR DE VRAI.
// ----------------------------------------------------------------------

namespace {
size_t non_space(const std::string& s) {
  size_t n = 0;
  for (char c : s) {
    if (c != ' ') ++n;
  }
  return n;
}

// UN FICHIER JETABLE SOUS /var/tmp (jamais /tmp -- tmpfs de 2,7 Go déjà
// rempli une fois par un essai de compilation). RAII : supprimé même si un
// REQUIRE rend la main tôt.
struct TempFile {
  std::string path;
  explicit TempFile(const std::string& name, const std::string& content) {
    path = "/var/tmp/" + name;
    const int fd = ::open(path.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
      const ssize_t ignore = ::write(fd, content.data(), content.size());
      (void)ignore;
      ::close(fd);
    }
  }
  ~TempFile() { ::unlink(path.c_str()); }
  TempFile(const TempFile&) = delete;
  TempFile& operator=(const TempFile&) = delete;
};
}  // namespace

// CRITÈRE N° 3 DU §14.5 : Viewport -> layout() -> une grille différente.
TEST(web_renderer_rewraps_when_the_viewport_narrows) {
  RendererCore core;
  const std::string url =
      "data:text/plain,un deux trois quatre cinq six sept huit neuf dix";
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 20}}, ToEngine{Navigate{0, url}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  const std::string large = row_text(*g1, 0);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{Viewport{0, 5, 20}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);
  const std::string narrow = row_text(*g2, 0);

  CHECK(narrow != large);
  // UNE RANGEE DE 5 COLONNES TIENT MOINS DE MOTS QU'UNE DE 60 : le repli
  // greedy commence par les MÊMES mots dans les deux cas, donc la rangée 0
  // large ne peut porter QUE AUTANT, ou plus, de caractères utiles.
  CHECK(non_space(large) > non_space(narrow));
}

// LE COMPTEUR DE layout() NE BOUGE PAS après cent défilements : la
// propriété qui décide de tout ce jalon (page.hpp). Repeindre depuis une
// liste d'affichage ≈ 50 µs, une mise en page complète ≈ 1 ms, le budget de
// trame est 33 ms.
TEST(web_renderer_scrolling_does_not_relayout) {
  RendererCore core;
  // « %0A », PAS UN VRAI '\n' DANS LA CHAÎNE C++ : le prétraitement WHATWG
  // (url.cpp:760) retire tout tabulation/retour à la ligne LITTÉRAL d'une
  // URL avant même l'analyse -- percent-encodé, «%0A» traverse intact et
  // load_data_url() le décode en un vrai octet 0x0A dans le corps.
  const std::string url =
      "data:text/plain,ligne1%0Aligne2%0Aligne3%0Aligne4%0Aligne5%0A"
      "ligne6%0Aligne7%0Aligne8%0Aligne9%0Aligne10";
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 3}}, ToEngine{Navigate{0, url}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  const uint32_t apres_chargement = layout_count(core, 0);
  CHECK(apres_chargement >= 1);
  const std::string rangee0_avant = row_text(*g1, 0);

  bool a_bouge = false;
  uint32_t seq = g1->seq;
  for (int i = 0; i < 100; ++i) {
    (void)core.feed(request_bytes({ToEngine{Credit{0, seq}}}));
    const std::string s = core.feed(request_bytes({
        ToEngine{KeyIn{0, static_cast<uint32_t>(i + 1), static_cast<uint16_t>(Key::PgDn),
                       0, 0}},
    }));
    // NOMMÉ AVANT DÉRÉFÉRENCEMENT : decode_back(s) rend un vecteur
    // TEMPORAIRE, et first_grid(decode_back(s)) rendrait un pointeur qui
    // pendrait dès la fin de cette instruction (le temporaire est détruit
    // juste après) -- exactement le use-after-free que confirme ASan.
    const auto msgs = decode_back(s);
    const Grid* g = first_grid(msgs);
    if (g == nullptr) continue;
    seq = g->seq;
    // PgDn DOIT VRAIMENT DÉFILER (pas seulement « ne pas relayouter ») :
    // sans cette assertion, un scroll_by() qui ne ferait jamais rien
    // survivrait à ce cas entier -- il ne relayoute jamais lui non plus.
    if (row_text(*g, 0) != rangee0_avant) a_bouge = true;
  }
  CHECK(a_bouge);
  CHECK_EQ(layout_count(core, 0), apres_chargement);
}

// ÉLARGIR LA FENÊTRE PENDANT QU'ON EST DÉFILÉ NE DOIT PAS BLANCHIR L'ÉCRAN
// (revue finale du jalon 1, I1 de la tranche 2). Le cas voisin
// `..._rewraps_when_the_viewport_narrows` RÉTRÉCIT le viewport -- le
// document s'allonge, st.scroll reste valide, et le défaut ne se voit pas.
// C'est l'ÉLARGISSEMENT qui raccourcit le document, et c'est le geste exact
// du critère 3 du §14.5.
TEST(web_renderer_widening_the_viewport_never_leaves_a_blank_page) {
  RendererCore core;
  const std::string url =
      "data:text/plain,alpha bravo charlie delta echo foxtrot golf hotel india "
      "juliett kilo lima mike november oscar papa quebec romeo sierra tango";
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 10, 5}}, ToEngine{Navigate{0, url}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  REQUIRE(non_space(row_text(*g1, 0)) > 0);

  // TOUT EN BAS DU DOCUMENT ÉTROIT, par des PgDn réels -- jamais en
  // touchant st.scroll à la main.
  uint32_t seq = g1->seq;
  for (int i = 0; i < 20; ++i) {
    (void)core.feed(request_bytes({ToEngine{Credit{0, seq}}}));
    const std::string s = core.feed(request_bytes({
        ToEngine{KeyIn{0, static_cast<uint32_t>(i + 1), static_cast<uint16_t>(Key::PgDn),
                       0, 0}},
    }));
    const auto msgs = decode_back(s);
    if (const Grid* g = first_grid(msgs)) seq = g->seq;
  }
  const auto it = core.tabs_for_tests().find(0);
  REQUIRE(it != core.tabs_for_tests().end());
  const uint32_t defile = it->second.scroll;
  REQUIRE(defile > 0);   // sans cela, ce cas ne mesurerait rien

  // ON ÉLARGIT : le document tient désormais en deux ou trois rangées, très
  // au-dessus desquelles le défilement d'avant pointe encore.
  (void)core.feed(request_bytes({ToEngine{Credit{0, seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{Viewport{0, 200, 5}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);

  size_t vus = 0;
  for (uint16_t y = 0; y < g2->rows; ++y) vus += non_space(row_text(*g2, y));
  CHECK(vus > 0);   // L'ASSERTION : jamais un écran blanc
  CHECK(row_text(*g2, 0).find("alpha") != std::string::npos);
  CHECK(core.tabs_for_tests().find(0)->second.scroll < defile);
}

// DÉFILER SOUS LA FIN NE PEINT PAS DU VIDE AU HASARD : sur un document
// COURT, PgDn répété reste borné à zéro (rien à défiler), et la seule ligne
// du document reste visible.
TEST(web_renderer_scroll_is_clamped_to_the_document) {
  RendererCore core;
  const std::string url = "data:text/plain,une seule ligne";
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 5}}, ToEngine{Navigate{0, url}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  CHECK(row_text(*g1, 0).find("une seule ligne") != std::string::npos);

  uint32_t seq = g1->seq;
  for (int i = 0; i < 10; ++i) {
    (void)core.feed(request_bytes({ToEngine{Credit{0, seq}}}));
    const std::string s = core.feed(request_bytes({
        ToEngine{KeyIn{0, static_cast<uint32_t>(i + 1), static_cast<uint16_t>(Key::PgDn),
                       0, 0}},
    }));
    // NOMMÉ AVANT DÉRÉFÉRENCEMENT : même raison que ci-dessus.
    const auto msgs = decode_back(s);
    const Grid* g = first_grid(msgs);
    if (g == nullptr) continue;
    seq = g->seq;
    CHECK(row_text(*g, 0).find("une seule ligne") != std::string::npos);
  }
}

// JAMAIS UN ÉCRAN VIDE : une URL invalide, un fichier absent, un schéma non
// supporté peignent tous une page qui NOMME la raison portée par
// Response::error -- le même argument que la bande d'erreur de la tâche 5.
TEST(web_renderer_names_the_reason_a_url_could_not_be_loaded) {
  struct Cas {
    std::string url;
    std::string doit_contenir;
  };
  const std::vector<Cas> cas = {
      {"file:///var/tmp/termos_9bis_ce_fichier_n_existe_pas.txt", "ouvrir"},
      {"https://example.invalid/", "schema"},
      {"un truc qui n'est pas une url", "invalide"},
  };
  for (const Cas& c : cas) {
    RendererCore core;
    const std::string sortie = core.feed(request_bytes({
        ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 10}}, ToEngine{Navigate{0, c.url}},
    }));
    const auto msgs = decode_back(sortie);
    const Grid* g = first_grid(msgs);
    CHECK(g != nullptr);
    if (g == nullptr) continue;

    bool nomme = false;
    bool non_vide = false;
    for (uint16_t y = 0; y < g->rows; ++y) {
      const std::string t = row_text(*g, y);
      if (t.find(c.doit_contenir) != std::string::npos) nomme = true;
      if (non_space(t) > 0) non_vide = true;
    }
    CHECK(nomme);
    CHECK(non_vide);
  }
}

// `Stop` A UN APPELANT, ET LA COUTURE DE LA TÂCHE 6 AUSSI : une mise en
// page assez longue pour que plusieurs consultations d'Interrupt aient
// lieu s'arrête bien avant d'avoir traité tout le document.
TEST(web_renderer_stop_aborts_a_long_layout) {
  // UN FICHIER, PAS UN data: GÉANT : Navigate.url est plafonné à
  // kMaxUrlBytes (64 Kio, web/wire/wire.cpp) -- un data: de deux millions
  // de caractères ferait échouer le DÉCODAGE de la trame elle-même
  // (frames_.fail(), RendererCore définitivement `failed()`), bien avant
  // d'atteindre parse_url(). Le corps, lui, n'est borné que par
  // Loader::kMaxDataUrlBytes une fois LU depuis Response::body -- d'où un
  // vrai fichier sur disque.
  const std::string enorme(2'000'000, 'x');
  TempFile fichier("termos_9bis_enorme.txt", enorme);

  int fds[2];
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
  struct FdGuard {
    int a, b;
    ~FdGuard() {
      ::close(a);
      ::close(b);
    }
  } guard{fds[0], fds[1]};

  RendererCore core;
  Interrupt interrupt([&] { return core.pump(fds[0]); });
  core.set_interrupt(interrupt);

  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 80, 20}}}));

  // DÉJÀ DANS LE TUBE AVANT feed() : pump() le lira PENDANT la mise en
  // page, sans le traiter -- exactement ce que ce cas doit prouver.
  const std::string stop_bytes = encode(ToEngine{Stop{0}});
  REQUIRE(::write(fds[1], stop_bytes.data(), stop_bytes.size()) ==
          static_cast<ssize_t>(stop_bytes.size()));

  // UN SEUL MOT GÉANT (aucun espace) : wrap_line() poll() À CHAQUE GLYPHE
  // sur cette branche dégénérée -- assez pour qu'une consultation
  // d'Interrupt ait lieu bien avant la fin des 2 000 000 caractères.
  (void)core.feed(request_bytes({ToEngine{Navigate{0, "file://" + fichier.path}}}));

  const auto it = core.tabs_for_tests().find(0);
  REQUIRE(it != core.tabs_for_tests().end());
  REQUIRE(it->second.page != nullptr);
  // DEUX PASSES : la premiere est bien interrompue -- c'est ce que ce cas a
  // toujours prouve -- et la seconde va au bout, ce que le J1 ne savait pas
  // faire. La hauteur seule ne distinguerait plus « interrompue puis
  // reprise » de « jamais interrompue » : il faut le compteur.
  CHECK_EQ(layout_count(core, 0), uint32_t(2));
  CHECK_EQ(it->second.page->height(), uint32_t(25000));
}

// LA MOITIE MANQUANTE DU CONTRAT D'INTERRUPTION, VUE DE BOUT EN BOUT.
//
// Au J1, `layout()` rendait `void` et `run()` posait `st.needs_layout =
// false` INCONDITIONNELLEMENT (renderer.cpp:442) : une mise en page
// interrompue par un `Stop` etait traitee comme TERMINEE. L'utilisateur qui
// appuyait sur Echap pendant la mise en page d'un gros fichier gardait un
// document tronque JUSQU'A CE QU'IL REDIMENSIONNE SA FENETRE -- c'est la
// seule autre facon dont `needs_layout` redevenait vrai (renderer.cpp:322).
//
// LE `Stop` EST DEJA DANS LE TUBE AVANT LA NAVIGATION : `pump()`, appelee
// depuis la Source de l'Interrupt PENDANT le balayage de la ligne, le lit
// et l'empile dans `inbox_` sans le traiter. Rien ici ne depend d'une
// horloge : le balayage cede la main par blocs de kScanChunk (4096) et
// Interrupt::poll() consulte sa source un passage sur kPollInterval (256),
// donc l'arret tombe au 1 048 576e octet -- tres en deca des 2 000 000.
TEST(web_renderer_an_interrupted_layout_is_resumed_within_the_same_feed) {
  // UN FICHIER, PAS UN data: GEANT : Navigate.url est plafonne a kMaxUrlBytes
  // (64 Kio, web/wire/wire.cpp) -- meme raison que
  // web_renderer_stop_aborts_a_long_layout, juste au-dessus.
  const std::string enorme(2'000'000, 'x');
  TempFile fichier("termos_j2_reprise.txt", enorme);

  int fds[2];
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
  struct FdGuard {
    int a, b;
    ~FdGuard() {
      ::close(a);
      ::close(b);
    }
  } guard{fds[0], fds[1]};

  RendererCore core;
  Interrupt interrupt([&] { return core.pump(fds[0]); });
  core.set_interrupt(interrupt);
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 80, 20}}}));

  const std::string stop_bytes = encode(ToEngine{Stop{0}});
  REQUIRE(::write(fds[1], stop_bytes.data(), stop_bytes.size()) ==
          static_cast<ssize_t>(stop_bytes.size()));

  (void)core.feed(request_bytes({ToEngine{Navigate{0, "file://" + fichier.path}}}));

  const auto it = core.tabs_for_tests().find(0);
  REQUIRE(it != core.tabs_for_tests().end());
  REQUIRE(it->second.page != nullptr);

  // DEUX PASSES, PAS UNE. Un compteur a 1 dirait « jamais interrompue » --
  // le cas ne prouverait alors rien du tout, et c'est exactement ainsi qu'un
  // cas de reprise devient complaisant.
  CHECK_EQ(layout_count(core, 0), uint32_t(2));
  // ET LE DOCUMENT EST COMPLET QUAND feed() REND LA MAIN. 2 000 000
  // caracteres sans la moindre espace, sur 80 colonnes : 25 000 rangees
  // pleines, exactement. Une hauteur partielle dirait « interrompue et
  // jamais reprise », c'est-a-dire le defaut que ce cas existe pour tuer.
  CHECK_EQ(it->second.page->height(), uint32_t(25000));
}

// `pump()` ALIMENTE, IL NE TRAITE PAS : un `Navigate` arrivé PENDANT une
// mise en page longue n'est traité qu'APRÈS elle, jamais pendant -- sans
// quoi le document bougerait sous les pieds de celui qui le parcourt.
TEST(web_renderer_a_navigate_arriving_during_a_long_layout_is_handled_after_it) {
  int fds[2];
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
  struct FdGuard {
    int a, b;
    ~FdGuard() {
      ::close(a);
      ::close(b);
    }
  } guard{fds[0], fds[1]};

  RendererCore core;
  Interrupt interrupt([&] { return core.pump(fds[0]); });
  core.set_interrupt(interrupt);

  const std::string a =
      core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 80, 20}}}));
  const auto msgs_a = decode_back(a);
  const Grid* g0 = first_grid(msgs_a);
  REQUIRE(g0 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g0->seq}}}));

  // DÉJÀ DANS LE TUBE AVANT LA MISE EN PAGE ÉNORME : un Stop (pour que ce
  // cas reste rapide, comme web_renderer_stop_aborts_a_long_layout) SUIVI
  // d'un second Navigate, qui ne doit être traité qu'une fois la première
  // mise en page revenue.
  const std::string queued =
      encode(ToEngine{Stop{0}}) +
      encode(ToEngine{Navigate{0, "data:text/plain,0123456789 fin de la seconde page"}});
  REQUIRE(::write(fds[1], queued.data(), queued.size()) ==
          static_cast<ssize_t>(queued.size()));

  // UN FICHIER, PAS UN data: GÉANT : même raison que
  // web_renderer_stop_aborts_a_long_layout -- Navigate.url est plafonné à
  // kMaxUrlBytes (64 Kio).
  const std::string enorme(2'000'000, 'x');
  TempFile fichier("termos_9bis_enorme_2.txt", enorme);
  const std::string b =
      core.feed(request_bytes({ToEngine{Navigate{0, "file://" + fichier.path}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g = first_grid(msgs_b);
  REQUIRE(g != nullptr);

  bool trouve = false;
  bool contamine = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    const std::string t = row_text(*g, y);
    if (t.find("fin de la seconde page") != std::string::npos) trouve = true;
    if (t.find('x') != std::string::npos) contamine = true;
  }
  CHECK(trouve);
  CHECK(!contamine);
}

// LE CHARGEMENT PRÉCÉDENT EST ANNULÉ, PAS EMPILÉ -- ET Loader::cancel()
// GAGNE SON APPELANT DE PRODUCTION.
// PAS SEULEMENT « LA SECONDE GAGNE » -- CE QUE apply_response() PROUVERAIT
// DÉJÀ TOUT SEUL PAR SON FILTRE D'IDENTIFIANT, cancel() OU PAS (voir le
// commentaire de ce filtre dans renderer.cpp) : la vraie preuve que
// Loader::cancel() a un effet est que la PREMIÈRE requête n'est JAMAIS
// SERVIE DU TOUT, pas seulement ignorée une fois revenue. Un fichier ÉNORME
// pour la première navigation rend ceci mesurable SANS HORLOGE : le lire
// (si, par bogue, cancel() ne l'empêchait pas) ferait consulter au moins
// une fois la Source de l'Interrupt PARTAGÉ (kPollInterval = 256 lectures
// de 64 Kio chacune) ; l'annulation le maintient à zéro.
TEST(web_renderer_a_second_navigate_cancels_the_first) {
  const std::string enorme(20u * 1024u * 1024u, 'x');  // ~320 blocs de 64 Kio
  TempFile premier("termos_9bis_jamais_servi.txt", enorme);
  const std::string petit_contenu = "seconde page";
  TempFile second("termos_9bis_servie.txt", petit_contenu);

  RendererCore core;
  // UNE SOURCE QUI NE DIT JAMAIS D'ARRÊTER, MAIS QUI EXISTE : sans elle,
  // Interrupt::poll() rend la main à sa toute première ligne (« sans
  // source ne s'arrête jamais ») et n'incrémente MÊME PAS son compteur --
  // polls_for_tests() resterait à zéro quoi qu'il arrive, et ce cas ne
  // prouverait rien du tout.
  Interrupt interrupt([] { return false; });
  core.set_interrupt(interrupt);

  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}},
      ToEngine{Viewport{0, 60, 10}},
      ToEngine{Navigate{0, "file://" + premier.path}},
      ToEngine{Navigate{0, "file://" + second.path}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  bool trouve_seconde = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    if (row_text(*g, y).find(petit_contenu) != std::string::npos) trouve_seconde = true;
  }
  CHECK(trouve_seconde);
  // LA PREUVE QUI DISTINGUE cancel() DE LA SEULE SUPERSESSION PAR
  // IDENTIFIANT : si le premier fichier (≈320 blocs de 64 Kio) avait été lu
  // -- même pour rien, même son résultat aussitôt jeté -- au moins un de
  // ces blocs aurait fait franchir kPollInterval à l'Interrupt partagé.
  CHECK_EQ(interrupt.polls_for_tests(), static_cast<size_t>(0));
}

// PgDn/PgUp AVANT TOUTE NAVIGATION (aucune page chargée) NE DOIT JAMAIS
// FAIRE PLANTER LE MOTEUR : scroll_by() garde `st.page` en premier, et
// c'est cette garde-ci qui l'exerce -- rien d'autre dans ce fichier n'a de
// raison d'envoyer PgDn sans qu'aucune page n'existe.
TEST(web_renderer_page_down_before_any_page_is_loaded_does_not_crash) {
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}},
      ToEngine{Viewport{0, 40, 10}},
      ToEngine{KeyIn{0, 1, static_cast<uint16_t>(Key::PgDn), 0, 0}},
  }));
  CHECK(!core.failed());
  const auto it = core.tabs_for_tests().find(0);
  REQUIRE(it != core.tabs_for_tests().end());
  CHECK(it->second.page == nullptr);
  CHECK_EQ(it->second.scroll, 0u);
}

// TUE M9 (« apply_response ne remet pas scroll à zéro ») : défiler UNE
// page, puis naviguer vers une AUTRE, plus courte que le défilement
// accumulé -- si le défilement n'était pas remis à zéro, la nouvelle page
// se peindrait ENTIÈREMENT VIDE (`abs_row >= rows_.size()` pour chaque
// rangée demandée, voir PlainTextPage::paint()), pas seulement décalée.
TEST(web_renderer_navigating_again_resets_the_scroll_position) {
  RendererCore core;
  const std::string doc1 =
      "data:text/plain,l1%0Al2%0Al3%0Al4%0Al5%0Al6%0Al7%0Al8%0Al9%0Al10";
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 3}}, ToEngine{Navigate{0, doc1}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  const std::string rangee0_avant = row_text(*g1, 0);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({
      ToEngine{KeyIn{0, 1, static_cast<uint16_t>(Key::PgDn), 0, 0}},
  }));
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);
  // CONFIRME QU'ON A BIEN DÉFILÉ (sinon le reste du cas ne prouve rien).
  REQUIRE(row_text(*g2, 0) != rangee0_avant);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g2->seq}}}));
  const std::string doc2 = "data:text/plain,PAGE SUIVANTE, UNE SEULE LIGNE";
  const std::string c = core.feed(request_bytes({ToEngine{Navigate{0, doc2}}}));
  const auto msgs_c = decode_back(c);
  const Grid* g3 = first_grid(msgs_c);
  REQUIRE(g3 != nullptr);
  // LA NOUVELLE PAGE COMMENCE EN HAUT, jamais au défilement hérité de la
  // précédente.
  CHECK(row_text(*g3, 0).find("PAGE SUIVANTE") != std::string::npos);
}

// ----------------------------------------------------------------------
// LES DIX CAS CI-DESSOUS TUENT CHACUN UNE SURVIVANTE DE LA CAMPAGNE DE
// MUTATION DE CETTE TÂCHE (voir task-9bis-report.md pour la correspondance
// M<n> -> cas). Aucun n'était dans le plan : ils ont été écrits APRÈS avoir
// constaté qu'une mutation donnée survivait à la suite filtrée d'alors.
// ----------------------------------------------------------------------

// TUE M22 (« Stop n'appelle plus interrupt_->request_stop() ») -- ET SANS
// AUCUN pump() : un `Stop` qui arrive dans le MÊME lot qu'un `Navigate`,
// traité par le chemin ORDINAIRE (std::visit, pas la pompe), doit lui aussi
// armer l'interruption -- sans quoi ce cas précis, qui ne câble aucune
// Interrupt externe, chargerait le fichier en entier.
TEST(web_renderer_a_stop_right_after_navigate_cancels_the_load_without_pump) {
  const std::string contenu = "ce contenu ne doit jamais s'afficher";
  TempFile fichier("termos_9bis_stop_ordinaire.txt", contenu);

  RendererCore core;  // AUCUN set_interrupt() : l'Interrupt par défaut, jamais de pompe.
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}},
      ToEngine{Viewport{0, 60, 10}},
      ToEngine{Navigate{0, "file://" + fichier.path}},
      ToEngine{Stop{0}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  bool interrompu = false;
  bool contamine = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    const std::string t = row_text(*g, y);
    if (t.find("interrompu") != std::string::npos) interrompu = true;
    if (t.find("ce contenu ne doit jamais") != std::string::npos) contamine = true;
  }
  CHECK(interrompu);
  CHECK(!contamine);
}

// TUE M10 (« apply_response ignore l'identifiant de la requête ») : deux
// onglets, l'onglet 1 navigue EN PREMIER (sa requête est donc servie EN
// PREMIER par poll(), FIFO), mais tabs_ est un std::map ORDONNÉ PAR TabId
// -- apply_response() visite l'onglet 0 avant l'onglet 1. Sans comparer
// l'identifiant de la requête à celui attendu par CHAQUE onglet, la
// première réponse (celle de l'onglet 1) serait appliquée au premier
// onglet trouvé AVEC une requête en attente -- l'onglet 0 -- au lieu de
// celui qui l'a réellement demandée.
TEST(web_renderer_a_response_is_applied_to_the_tab_that_requested_it) {
  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Open{1}},
      ToEngine{Viewport{0, 40, 10}}, ToEngine{Viewport{1, 40, 10}},
      ToEngine{Navigate{1, "data:text/plain,PAGE POUR L'ONGLET UN"}},
      ToEngine{Navigate{0, "data:text/plain,PAGE POUR L'ONGLET ZERO"}},
  }));
  const auto it0 = core.tabs_for_tests().find(0);
  const auto it1 = core.tabs_for_tests().find(1);
  REQUIRE(it0 != core.tabs_for_tests().end());
  REQUIRE(it1 != core.tabs_for_tests().end());
  REQUIRE(it0->second.page != nullptr);
  REQUIRE(it1->second.page != nullptr);
  CHECK_EQ(it0->second.page->text_in_range(SourcePos{0}, SourcePos{1000}),
           std::string("PAGE POUR L'ONGLET ZERO"));
  CHECK_EQ(it1->second.page->text_in_range(SourcePos{0}, SourcePos{1000}),
           std::string("PAGE POUR L'ONGLET UN"));
}

// TUE M12 (« pump ignore un protocole félon ») : un tag inconnu, déjà dans
// le tube, doit arrêter une mise en page longue tout autant qu'un `Stop` --
// un moteur félon ne mérite pas d'attendre son tour.
TEST(web_renderer_a_felon_message_during_a_long_layout_aborts_it_too) {
  TempFile fichier("termos_9bis_felon.txt", std::string(2'000'000, 'x'));

  int fds[2];
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
  struct FdGuard {
    int a, b;
    ~FdGuard() {
      ::close(a);
      ::close(b);
    }
  } guard{fds[0], fds[1]};

  RendererCore core;
  Interrupt interrupt([&] { return core.pump(fds[0]); });
  core.set_interrupt(interrupt);

  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 80, 20}}}));

  std::string felon;
  felon += static_cast<char>(0xEE);
  felon += std::string(4, '\0');
  REQUIRE(::write(fds[1], felon.data(), felon.size()) == static_cast<ssize_t>(felon.size()));

  (void)core.feed(request_bytes({ToEngine{Navigate{0, "file://" + fichier.path}}}));

  const auto it = core.tabs_for_tests().find(0);
  REQUIRE(it != core.tabs_for_tests().end());
  REQUIRE(it->second.page != nullptr);
  CHECK(it->second.page->height() < 1000u);
}

// TUE M13 (« pump traite un EOF comme s'il restait du travail ») : le
// démon qui ferme son bout du tube pendant une mise en page longue doit
// l'arrêter tout autant qu'un `Stop` -- plus rien d'utile ne peut arriver.
TEST(web_renderer_the_engine_socket_closing_during_a_long_layout_aborts_it_too) {
  TempFile fichier("termos_9bis_eof.txt", std::string(2'000'000, 'x'));

  int fds[2];
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
  ::close(fds[1]);  // LE « DÉMON » A DÉJÀ FERMÉ SON BOUT.
  struct FdGuard {
    int a;
    ~FdGuard() { ::close(a); }
  } guard{fds[0]};

  RendererCore core;
  Interrupt interrupt([&] { return core.pump(fds[0]); });
  core.set_interrupt(interrupt);

  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 80, 20}}}));
  (void)core.feed(request_bytes({ToEngine{Navigate{0, "file://" + fichier.path}}}));

  const auto it = core.tabs_for_tests().find(0);
  REQUIRE(it != core.tabs_for_tests().end());
  REQUIRE(it->second.page != nullptr);
  CHECK(it->second.page->height() < 1000u);
}

// TUE M15 (« Navigate ne remet plus l'interrupt à zéro ») : après qu'une
// mise en page a été interrompue, une NOUVELLE navigation vers un AUTRE
// fichier -- interruptible lui aussi (load_file()) -- ne doit PAS hériter
// du drapeau `stopped_` laissé par la précédente : sans la remise à zéro
// propre à Navigate, son tout premier octet la verrait déjà « interrompue ».
TEST(web_renderer_a_navigate_after_a_stop_is_not_itself_aborted) {
  TempFile enorme_fichier("termos_9bis_apres_stop_gros.txt", std::string(2'000'000, 'x'));
  const std::string contenu2 = "0123456789 deuxieme fichier charge sans encombre";
  TempFile petit_fichier("termos_9bis_apres_stop_petit.txt", contenu2);

  int fds[2];
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
  struct FdGuard {
    int a, b;
    ~FdGuard() {
      ::close(a);
      ::close(b);
    }
  } guard{fds[0], fds[1]};

  RendererCore core;
  Interrupt interrupt([&] { return core.pump(fds[0]); });
  core.set_interrupt(interrupt);

  const std::string a =
      core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 80, 20}}}));
  const auto msgs_a = decode_back(a);
  const Grid* g0 = first_grid(msgs_a);
  REQUIRE(g0 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g0->seq}}}));

  // DÉJÀ DANS LE TUBE : un Stop (pour arrêter vite la mise en page énorme),
  // suivi d'un second Navigate vers un AUTRE fichier.
  const std::string queued =
      encode(ToEngine{Stop{0}}) +
      encode(ToEngine{Navigate{0, "file://" + petit_fichier.path}});
  REQUIRE(::write(fds[1], queued.data(), queued.size()) ==
          static_cast<ssize_t>(queued.size()));

  const std::string b =
      core.feed(request_bytes({ToEngine{Navigate{0, "file://" + enorme_fichier.path}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g = first_grid(msgs_b);
  REQUIRE(g != nullptr);

  bool trouve = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    if (row_text(*g, y).find("deuxieme fichier charge sans encombre") != std::string::npos) {
      trouve = true;
      break;
    }
  }
  CHECK(trouve);
}

// TUE M24 (« needs_layout ne remet plus l'interrupt à zéro ») : après
// qu'une mise en page a été interrompue, un simple REDIMENSIONNEMENT (pas
// une nouvelle navigation -- donc SANS passer par le reset() de Navigate)
// doit tout de même mener sa mise en page JUSQU'AU BOUT.
TEST(web_renderer_a_resize_after_a_stop_is_not_itself_aborted) {
  TempFile fichier("termos_9bis_resize_apres_stop.txt", std::string(2'000'000, 'x'));

  int fds[2];
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
  struct FdGuard {
    int a, b;
    ~FdGuard() {
      ::close(a);
      ::close(b);
    }
  } guard{fds[0], fds[1]};

  RendererCore core;
  Interrupt interrupt([&] { return core.pump(fds[0]); });
  core.set_interrupt(interrupt);

  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 80, 20}}}));
  const std::string stop_bytes = encode(ToEngine{Stop{0}});
  REQUIRE(::write(fds[1], stop_bytes.data(), stop_bytes.size()) ==
          static_cast<ssize_t>(stop_bytes.size()));
  (void)core.feed(request_bytes({ToEngine{Navigate{0, "file://" + fichier.path}}}));

  const auto it_avant = core.tabs_for_tests().find(0);
  REQUIRE(it_avant != core.tabs_for_tests().end());
  REQUIRE(it_avant->second.page != nullptr);
  CHECK_EQ(layout_count(core, 0), uint32_t(2));      // interrompue PUIS reprise
  CHECK_EQ(it_avant->second.page->height(), uint32_t(25000));

  // AUCUN Stop CETTE FOIS : le redimensionnement seul doit réussir sa mise
  // en page JUSQU'AU BOUT, même si l'interrupt est resté armé.
  (void)core.feed(request_bytes({ToEngine{Viewport{0, 40, 20}}}));
  const auto it_apres = core.tabs_for_tests().find(0);
  REQUIRE(it_apres != core.tabs_for_tests().end());
  REQUIRE(it_apres->second.page != nullptr);
  CHECK_EQ(it_apres->second.page->height(), uint32_t(50000));
}

// TUE M17 (« Navigate ne suit plus la base pour la prochaine résolution »)
// : navigue d'abord vers un RÉPERTOIRE, puis vers un nom RELATIF seul --
// qui ne peut se résoudre que si RendererCore fait suivre l'URL précédente
// comme base à parse_url().
TEST(web_renderer_resolves_a_relative_navigation_against_the_previous_url) {
  const std::string dir = "/var/tmp/termos_9bis_relatif";
  ::mkdir(dir.c_str(), 0700);
  const std::string cible = dir + "/cible.txt";
  const std::string contenu = "trouve par resolution relative";
  const int fd = ::open(cible.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
  REQUIRE(fd >= 0);
  const ssize_t ecrit = ::write(fd, contenu.data(), contenu.size());
  (void)ecrit;
  ::close(fd);
  struct Nettoyage {
    std::string f, d;
    ~Nettoyage() {
      ::unlink(f.c_str());
      ::rmdir(d.c_str());
    }
  } nettoyage{cible, dir};

  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}},
      ToEngine{Viewport{0, 60, 10}},
      ToEngine{Navigate{0, "file://" + dir + "/"}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g0 = first_grid(msgs_a);
  REQUIRE(g0 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g0->seq}}}));

  const std::string b = core.feed(request_bytes({ToEngine{Navigate{0, "cible.txt"}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g = first_grid(msgs_b);
  REQUIRE(g != nullptr);
  bool trouve = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    if (row_text(*g, y).find("trouve par resolution relative") != std::string::npos) {
      trouve = true;
      break;
    }
  }
  CHECK(trouve);
}

// TUE M21 (« molette haut/bas inversés ») ET M26 (« kWheelScrollRows devient
// zéro ») : la molette doit vraiment défiler, dans le bon sens, et revenir
// en arrière dans l'autre.
TEST(web_renderer_mouse_wheel_scrolls_in_the_right_direction) {
  RendererCore core;
  const std::string url =
      "data:text/plain,ligne1%0Aligne2%0Aligne3%0Aligne4%0Aligne5%0A"
      "ligne6%0Aligne7%0Aligne8%0Aligne9%0Aligne10";
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 3}}, ToEngine{Navigate{0, url}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  const std::string rangee0_avant = row_text(*g1, 0);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({
      ToEngine{MouseIn{0, 1, static_cast<uint8_t>(MouseAction::WheelDown), 0, 0, 0, 0}},
  }));
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);
  const std::string rangee0_apres_bas = row_text(*g2, 0);
  // LA MOLETTE VERS LE BAS FAIT VRAIMENT AVANCER : la rangée 0 a changé.
  CHECK(rangee0_apres_bas != rangee0_avant);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g2->seq}}}));
  const std::string c = core.feed(request_bytes({
      ToEngine{MouseIn{0, 2, static_cast<uint8_t>(MouseAction::WheelUp), 0, 0, 0, 0}},
  }));
  const auto msgs_c = decode_back(c);
  const Grid* g3 = first_grid(msgs_c);
  REQUIRE(g3 != nullptr);
  // ET LA MOLETTE VERS LE HAUT REVIENT EN ARRIÈRE, au même pas.
  CHECK_EQ(row_text(*g3, 0), rangee0_avant);
}

// TUE M23 (« needs_layout garde retirée (cols) ») : naviguer AVANT que le
// viewport ne soit connu ne doit déclencher AUCUNE mise en page prématurée
// (à une largeur bidon de 1) -- seulement UNE, une fois la largeur connue.
TEST(web_renderer_does_not_lay_out_before_the_viewport_is_known) {
  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Navigate{0, "data:text/plain,contenu"}},
  }));
  CHECK_EQ(layout_count(core, 0), 0u);
  (void)core.feed(request_bytes({ToEngine{Viewport{0, 40, 10}}}));
  CHECK_EQ(layout_count(core, 0), 1u);
}

// TUE UNE VARIANTE COMPILABLE DE M18 (« Viewport relayoute même sans
// changement de largeur ») : un redimensionnement qui ne change QUE la
// hauteur ne doit PAS relancer layout() -- seule la largeur le justifie
// (voir le commentaire de la branche Viewport dans renderer.cpp).
TEST(web_renderer_a_height_only_resize_does_not_relayout) {
  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}},
      ToEngine{Navigate{0, "data:text/plain,contenu"}},
  }));
  const auto msgs_a = decode_back(a);
  REQUIRE(first_grid(msgs_a) != nullptr);
  const uint32_t apres_chargement = layout_count(core, 0);
  CHECK(apres_chargement >= 1);

  // MÊME LARGEUR (40), SEULE LA HAUTEUR CHANGE (10 -> 5).
  (void)core.feed(request_bytes({ToEngine{Viewport{0, 40, 5}}}));
  CHECK_EQ(layout_count(core, 0), apres_chargement);
}

// TUE M27 (« pump() ne boucle plus, une seule lecture ») : un message
// DÉJÀ ENTIÈREMENT DANS LE TUBE mais PLUS GROS QUE LE TAMPON D'UN SEUL
// recv() (au moins 4 Kio) doit être décodé EN ENTIER par une SEULE
// consultation de la Source -- pas seulement partiellement, en laissant le
// reste moisir dans le tube jusqu'à une consultation ultérieure qui
// pourrait ne jamais venir (une mise en page peut très bien se terminer
// avant qu'une deuxième consultation n'ait lieu, comme c'est le cas ici).
//
// LA RUSE POUR RENDRE CECI VÉRIFIABLE SANS DÉPENDRE DU CONTENU CHARGÉ :
// l'URL en attente est un `data:` dont l'en-tête MIME (avant la virgule)
// est énorme -- gonflant le CADRE du message bien au-delà de 4 Kio -- mais
// dont le CORPS (après la virgule, ce qui est réellement mis en page) est
// minuscule. Le document EN COURS de chargement, lui, est juste assez
// long (plusieurs mots) pour qu'une seule consultation de la Source ait
// lieu pendant sa mise en page -- ni plus, ni moins.
TEST(web_renderer_pump_drains_a_message_larger_than_one_read_in_a_single_poll) {
  int fds[2];
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
  struct FdGuard {
    int a, b;
    ~FdGuard() {
      ::close(a);
      ::close(b);
    }
  } guard{fds[0], fds[1]};

  RendererCore core;
  int consultations = 0;
  Interrupt interrupt([&] {
    ++consultations;
    return core.pump(fds[0]);
  });
  core.set_interrupt(interrupt);

  const std::string a =
      core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 80, 20}}}));
  const auto msgs_a = decode_back(a);
  const Grid* g0 = first_grid(msgs_a);
  REQUIRE(g0 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g0->seq}}}));

  // ~9 Ko sur le fil (l'en-tête MIME gonflé), un corps de quelques octets.
  const std::string long_url =
      "data:" + std::string(9000, 'a') + ",MARQUEUR COURT";
  const std::string queued = encode(ToEngine{Navigate{0, long_url}});
  REQUIRE(::write(fds[1], queued.data(), queued.size()) ==
          static_cast<ssize_t>(queued.size()));

  // ~240 caractères, plusieurs mots : la mise en page de CE document ne
  // consulte la Source qu'UNE SEULE FOIS (mesuré).
  std::string moyen;
  for (int i = 0; i < 60; ++i) moyen += "mot ";
  const std::string b =
      core.feed(request_bytes({ToEngine{Navigate{0, "data:text/plain," + moyen}}}));

  // LA PRÉMISSE QUI FAIT TENIR CE CAS, VÉRIFIÉE, PAS SUPPOSÉE : si cette
  // mise en page avait consulté la Source une DEUXIÈME fois, un pump()
  // muté (une seule lecture, jamais de boucle) aurait pu assembler le
  // message de ~9 Ko en DEUX lectures partielles séparées -- une par
  // consultation -- et l'assertion plus bas passerait alors MÊME SOUS LE
  // MUTANT, sans plus rien prouver. Sans cette ligne, un futur changement
  // de la longueur du document ou de la cadence de poll() de wrap_line()
  // transformerait ce cas en faux négatif silencieux.
  CHECK_EQ(consultations, 1);

  const auto msgs_b = decode_back(b);
  const Grid* g = first_grid(msgs_b);
  REQUIRE(g != nullptr);
  // LE MESSAGE EN ATTENTE A ÉTÉ TRAITÉ DANS LE MÊME feed() : la page
  // affichée est déjà la SECONDE navigation (celle mise en file dans le
  // tube), pas la première.
  CHECK(row_text(*g, 0).find("MARQUEUR COURT") != std::string::npos);
}

// ⚠️ LE CAS QUI DÉFINIT LA TÂCHE 2 : un .html sur le disque, ouvert par le VRAI
// moteur, et ses paragraphes à l'écran. Il passe par Navigate -> parse_url ->
// Loader::start -> Loader::poll -> apply_response -> make_page -> HtmlPage ->
// layout -> paint -> encode. Aucun maillon simulé.
TEST(web_renderer_opens_an_html_file_and_shows_its_paragraphs) {
  TempFile fichier("termos_j2_page.html",
                   "<!DOCTYPE html>\n<html><head><title>T</title></head>\n"
                   "<body>\n  <p>Premier paragraphe</p>\n  <p>Second</p>\n</body></html>\n");
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}},
      ToEngine{Navigate{0, "file://" + fichier.path}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  // ⚠️ CORRECTION DU CORPS DE LA TÂCHE 2 : il écrivait
  // `CHECK_EQ(non_space(row_text(*g, 0)), std::string("Premierparagraphe"))`.
  // `non_space()` (l. 593) COMPTE les caractères non blancs et rend un
  // `size_t` -- elle ne retire pas les blancs et ne rend pas de chaîne. La
  // ligne ne compilait pas (« no match for operator== (long unsigned int,
  // std::string) »). La forme retenue est celle de la ligne suivante, qui
  // est PLUS forte : le texte exact, en tête de rangée, et la rangée pleine.
  CHECK_EQ(row_text(*g, 0).find("Premier paragraphe"), size_t(0));
  CHECK_EQ(row_text(*g, 0).size(), size_t(40));
  CHECK_EQ(row_text(*g, 2).find("Second"), size_t(0));

  // ET LES BALISES NE SONT NULLE PART À L'ÉCRAN : c'est ce qui distingue une
  // page ANALYSÉE d'un fichier affiché tel quel, et c'est la moitié de
  // l'assertion qu'un plan oublie.
  for (uint16_t y = 0; y < 10; ++y) {
    CHECK(row_text(*g, y).find('<') == std::string::npos);
  }
}

namespace {

// Dépose une fixture sur le disque. /var/tmp, JAMAIS /tmp : c'est un tmpfs
// de 2,7 Go qu'une compilation d'essai a déjà rempli.
std::string depose(std::string_view nom, std::string_view contenu) {
  const std::string chemin = "/var/tmp/termos_j2_" + std::string(nom);
  const int fd = ::open(chemin.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
  if (fd >= 0) {
    const ssize_t n = ::write(fd, contenu.data(), contenu.size());
    (void)n;
    ::close(fd);
  }
  return "file://" + chemin;
}

const TabState* onglet(const RendererCore& core, TabId t) {
  const auto it = core.tabs_for_tests().find(t);
  return it == core.tabs_for_tests().end() ? nullptr : &it->second;
}

const Status* first_status(const std::vector<FromEngine>& v) {
  for (const auto& m : v) {
    if (const Status* s = std::get_if<Status>(&m)) return s;
  }
  return nullptr;
}

}  // namespace

TEST(web_renderer_a_click_on_a_link_navigates_to_it) {
  // LE CHEMIN COMPLET, ENTIÈREMENT EXPRIMABLE AVEC L'EXISTANT :
  // MouseIn{Press} -> Page::link_at() -> Loader::start(). Pas un octet de
  // protocole en plus. La branche Press n'existait PAS au J1 --
  // renderer.cpp:365-391 ne traitait que la molette.
  const std::string cible = depose("cible.html", "<body><p>ARRIVEE</p></body>");
  (void)cible;
  const std::string depart =
      depose("depart.html", "<body><p><a href=\"termos_j2_cible.html\">SUIVRE</a></p></body>");

  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 10}}, ToEngine{Navigate{0, depart}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);

  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g1->rows && !trouve; ++y) {
    const size_t i = row_text(*g1, y).find("SUIVRE");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);
  bool arrive = false;
  for (uint16_t y = 0; y < g2->rows; ++y) {
    if (row_text(*g2, y).find("ARRIVEE") != std::string::npos) arrive = true;
  }
  CHECK(arrive);
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK(st->url.find("cible.html") != std::string::npos);
}

// ⚠️ LE CRITICAL DE LA TRANCHE 5 : UN CLIC SUR `<` TUAIT LE MOTEUR.
// `activate_link()` bornait la longueur de l'URL sérialisée avant de la ranger
// dans `st.url` ; les deux branches d'historique écrivaient le MÊME champ par
// le MÊME chemin SANS la borne. Or `Url::serialize()` pourcent-encode : une
// `data:` de texte accentué de 48 015 octets, ACCEPTÉE par le fil, sérialise à
// 144 015 octets -- le `Status` émis est alors refusé par `FromEngineDecoder`,
// `FrameReader::failed_` n'est jamais remis à faux, et `browser.cpp` conclut
// par un SIGKILL au moteur avec « le moteur a envoyé n'importe quoi ».
//
// ⚠️ IL ASSERTE L'ÉTAT, PAS LE CODE DE RETOUR : le dégât n'est pas « l'appel a
// échoué », c'est « une trame que le pair refuse a été émise ». Le cas vérifie
// donc que le Status émis reste ENCODABLE, c'est-à-dire re-décodable.
TEST(web_renderer_a_history_entry_too_long_to_send_never_reaches_the_wire) {
  // Une data: d'accents : chaque octet non-ASCII devient %XX à la
  // sérialisation, donc x3. 30 000 « é » = 60 000 octets tapés (sous les
  // 65 536 du fil), 180 000 sérialisés (bien au-dessus).
  std::string longue = "data:text/html,";
  for (int i = 0; i < 30000; ++i) longue += "\xc3\xa9";
  CHECK(longue.size() < web::kMaxUrlBytes);

  const std::string court = depose("retour_court.html", "<body><p>COURT</p></body>");

  RendererCore core;
  const std::string un = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 10}}, ToEngine{Navigate{0, longue}},
  }));
  const auto msgs_un = decode_back(un);
  const Grid* g0 = first_grid(msgs_un);
  REQUIRE(g0 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g0->seq}}}));
  const std::string deux = core.feed(request_bytes({ToEngine{Navigate{0, court}}}));
  const auto msgs_deux = decode_back(deux);
  const Grid* gd = first_grid(msgs_deux);
  REQUIRE(gd != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, gd->seq}}}));
  const TabState* avant = onglet(core, 0);
  REQUIRE(avant != nullptr);
  REQUIRE_EQ(avant->back.size(), size_t{1});

  const std::string octets = core.feed(request_bytes({ToEngine{HistoryBack{0}}}));

  // (1) L'ÉTAT : `st.url` ne porte JAMAIS plus que ce que le fil accepte.
  const TabState* apres = onglet(core, 0);
  REQUIRE(apres != nullptr);
  CHECK(apres->url.size() <= web::kMaxUrlBytes);

  // (2) LE DÉGÂT LUI-MÊME : tout ce que le moteur a émis se redécode. Sans la
  //     garde, `FromEngineDecoder` pose `fail()` et rend ZÉRO message.
  FromEngineDecoder d;
  size_t vus = 0;
  d.feed(octets);
  while (d.next().has_value()) ++vus;
  CHECK(!d.failed());
  CHECK(vus > size_t(0));
}

// ⚠️ LE JUMEAU, DE L'AUTRE CÔTÉ DU FIL. `<` n'est pas le seul chemin qui
// fabrique une URL : `HistoryForward` en est un aussi, et il empruntait le
// même `start_load()` sans garde. La garde vit désormais chez l'ÉCRIVAIN de
// `st.url`, pas chez chacun de ses trois appelants.
TEST(web_renderer_the_forward_button_is_guarded_like_the_back_button) {
  std::string longue = "data:text/html,";
  for (int i = 0; i < 30000; ++i) longue += "\xc3\xa9";
  const std::string court = depose("avant_court.html", "<body><p>COURT</p></body>");

  RendererCore core;
  const std::string un = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 10}}, ToEngine{Navigate{0, court}},
  }));
  const auto msgs_un = decode_back(un);
  const Grid* g0 = first_grid(msgs_un);
  REQUIRE(g0 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g0->seq}}}));
  const std::string deux = core.feed(request_bytes({ToEngine{Navigate{0, longue}}}));
  const auto msgs_deux2 = decode_back(deux);
  const Grid* g1b = first_grid(msgs_deux2);
  REQUIRE(g1b != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g1b->seq}}}));
  const std::string ret = core.feed(request_bytes({ToEngine{HistoryBack{0}}}));
  const auto msgs_ret = decode_back(ret);
  const Grid* gr = first_grid(msgs_ret);
  REQUIRE(gr != nullptr);
  (void)core.feed(request_bytes({ToEngine{Credit{0, gr->seq}}}));
  const TabState* milieu = onglet(core, 0);
  REQUIRE(milieu != nullptr);
  REQUIRE_EQ(milieu->forward.size(), size_t{1});

  const std::string octets = core.feed(request_bytes({ToEngine{HistoryForward{0}}}));
  const TabState* apres = onglet(core, 0);
  REQUIRE(apres != nullptr);
  CHECK(apres->url.size() <= web::kMaxUrlBytes);
  FromEngineDecoder d;
  d.feed(octets);
  size_t vus = 0;
  while (d.next().has_value()) ++vus;
  CHECK(!d.failed());
  CHECK(vus > size_t(0));
}

// UN `href` INANALYSABLE DOIT LE DIRE. Le §13 distingue deux lignes : « clic
// sur une cellule sans nœud, ou sur un nœud sans href » -> rien ne se passe ;
// « href non analysable contre la base » -> page « URL invalide : … ». La
// seconde n'existait pas : `link_at()` rendait le même `nullopt` pour les deux
// et le clic était SILENCIEUX, sur un jalon « souris d'abord ».
TEST(web_renderer_a_click_on_an_unparsable_href_says_so) {
  const std::string url =
      depose("hrefcasse.html", "<body><p><a href=\"http://[casse\">HREFCASSE</a></p></body>");
  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 10}}, ToEngine{Navigate{0, url}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g1->rows && !trouve; ++y) {
    const size_t i = row_text(*g1, y).find("HREFCASSE");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);
  // ⚠️ CHERCHÉ DANS LA GRILLE REJOUÉE, jamais dans le flux brut.
  bool dit = false;
  for (uint16_t y = 0; y < g2->rows; ++y) {
    if (row_text(*g2, y).find("URL invalide") != std::string::npos) dit = true;
  }
  CHECK(dit);
}

// `<` ENTRE DEUX ANCRES DU MÊME DOCUMENT NE RECHARGE PLUS RIEN.
// La règle « même document » vivait sur le chemin du CLIC et pas sur sa marche
// arrière : `<` relisait le fichier sur le disque et réanalysait tout l'arbre.
// ⚠️ LE CAS LE PROUVE EN RÉÉCRIVANT LE FICHIER ENTRE L'ALLER ET LE RETOUR --
// asserter « le retour a marché » ne discrimine rien, c'est le RECHARGEMENT
// qui est le dégât.
TEST(web_renderer_going_back_between_two_anchors_does_not_reload) {
  const std::string url = depose(
      "ancres.html",
      "<body><p id=\"a\">AVANT</p><p style=\"x\">.</p><p id=\"b\">BAS</p>"
      "<p><a href=\"#b\">VERSB</a></p></body>");
  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 10}},
      ToEngine{Navigate{0, url + "#a"}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g1->rows && !trouve; ++y) {
    const size_t i = row_text(*g1, y).find("VERSB");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  (void)core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));

  // LE FICHIER CHANGE SOUS LES PIEDS DU MOTEUR.
  (void)depose("ancres.html", "<body><p id=\"a\">APRES</p></body>");

  (void)core.feed(request_bytes({ToEngine{HistoryBack{0}}}));
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  // (1) LE RETOUR A EU LIEU.
  CHECK(st->url.find("#a") != std::string::npos);
  // (2) ET LE DOCUMENT N'A PAS ÉTÉ RELU : « AVANT » est toujours là, « APRES »
  //     n'y est pas. Sans la règle, le retour affichait le NOUVEAU contenu --
  //     et une page d'erreur si le fichier avait disparu.
  REQUIRE(st->page != nullptr);
  Grid g;
  st->page->paint(g, 0, 10);
  std::string tout;
  for (uint16_t y = 0; y < g.rows; ++y) tout += row_text(g, y);
  CHECK(tout.find("AVANT") != std::string::npos);
  CHECK(tout.find("APRES") == std::string::npos);
}

// `title` EST DISCRIMINANT DANS same_status(), ET LE COMMENTAIRE DISAIT LE
// CONTRAIRE (« elle vaut toujours "Navigateur" aujourd'hui »). Depuis que
// Status::title vient de Page::title(), deux Status peuvent ne différer QUE
// par lui : un mainteneur qui croyait la prose et retirait la comparaison
// supprimait le second, et la barre de titre du bureau restait « Navigateur »
// pour toujours sur toute page mise en page après son premier Status.
TEST(web_renderer_a_status_that_differs_only_by_its_title_is_sent) {
  const std::string url =
      depose("titre.html", "<html><head><title>VRAI TITRE</title></head>"
                           "<body><p>corps</p></body></html>");
  RendererCore core;
  // Open + Navigate SANS Viewport : la page n'est pas encore mise en page,
  // donc le premier Status porte encore le titre par défaut.
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Navigate{0, url}},
  }));
  const auto msgs_a = decode_back(a);
  const Status* s1 = first_status(msgs_a);
  REQUIRE(s1 != nullptr);

  const std::string b = core.feed(request_bytes({ToEngine{Viewport{0, 60, 10}}}));
  const auto msgs_b = decode_back(b);
  const Status* s2 = first_status(msgs_b);
  REQUIRE(s2 != nullptr);

  // LE POINT : ils ne diffèrent QUE par le titre.
  CHECK_EQ(s1->tab, s2->tab);
  CHECK_EQ(s1->url, s2->url);
  CHECK(s1->title != s2->title);
  CHECK_EQ(s2->title, std::string("VRAI TITRE"));
}

// UN FRAGMENT VIDE DÉSIGNE LE HAUT DU DOCUMENT. `element_by_id("")` cherchait
// la clé vide dans la table, que Mutation::set_attr() enregistre SANS GARDE
// pour un `id=""` : mesuré, sur une page portant un `<p id="">`, `...#`
// défilait à 80 au lieu de 0.
TEST(web_renderer_an_empty_fragment_scrolls_to_the_top) {
  std::string html = "<body><p>haut</p>";
  for (int i = 0; i < 40; ++i) html += "<p>remplissage</p>";
  html += "<p id=\"\">vide</p></body>";
  const std::string url = depose("fragvide.html", html);

  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 10}}, ToEngine{Navigate{0, url + "#"}},
  }));
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK_EQ(st->scroll, uint32_t(0));
}

TEST(web_renderer_a_click_that_hits_no_link_does_nothing_at_all) {
  const std::string url = depose("simple.html", "<body><p>rien du tout</p></body>");
  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 10}}, ToEngine{Navigate{0, url}},
  }));
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  const Page* avant = st->page.get();
  const std::string url_avant = st->url;

  (void)core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, 2, 0, 0}}}));
  const TabState* apres = onglet(core, 0);
  REQUIRE(apres != nullptr);
  CHECK(apres->page.get() == avant);
  CHECK_EQ(apres->url, url_avant);
  CHECK(!apres->pending_request.has_value());
}

TEST(web_renderer_a_fragment_link_scrolls_without_reloading_anything) {
  // ⚠️ SANS CETTE RÈGLE, chaque <a href="#haut"> d'une table des matières
  // relance un Loader::start(), remet st.scroll à zéro dans
  // apply_response() AVANT que le fragment ne soit appliqué, et
  // reconstruit tout l'arbre -- un aller-retour complet pour un
  // déplacement de curseur.
  std::string html = "<body><p><a href=\"#bas\">DESCENDRE</a></p>";
  for (int i = 0; i < 40; ++i) html += "<p>remplissage</p>";
  html += "<p id=\"bas\">TOUT EN BAS</p></body>";
  const std::string url = depose("ancres.html", html);

  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 8}}, ToEngine{Navigate{0, url}},
  }));
  // NOMMÉ AVANT DÉRÉFÉRENCEMENT (DIVERGENCE DÉCLARÉE, rapport de tâche) :
  // le pseudocode du brief écrivait `first_grid(decode_back(a))` en une
  // seule expression -- decode_back(a) rend un vecteur TEMPORAIRE, et le
  // pointeur que first_grid() y prend pend dès la fin de cette
  // instruction. Même piège, même correctif que le commentaire de
  // web_renderer_scrolling_does_not_relayout (l. 679-682) : ASan le
  // confirme en heap-use-after-free.
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);
  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g1->rows && !trouve; ++y) {
    const size_t i = row_text(*g1, y).find("DESCENDRE");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);

  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  const Page* page_avant = st->page.get();
  CHECK_EQ(st->scroll, uint32_t(0));

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));

  const TabState* apres = onglet(core, 0);
  REQUIRE(apres != nullptr);
  // LA MÊME PAGE, LE MÊME OBJET : rien n'a été rechargé ni rebâti.
  CHECK(apres->page.get() == page_avant);
  CHECK(!apres->pending_request.has_value());
  CHECK(apres->scroll > 0);
  CHECK(apres->url.find("#bas") != std::string::npos);
  // ET L'HISTORIQUE A BIEN AVANCÉ : un fragment est une entrée.
  CHECK_EQ(apres->back.size(), size_t(1));

  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);
  bool en_bas = false;
  for (uint16_t y = 0; y < g2->rows; ++y) {
    if (row_text(*g2, y).find("TOUT EN BAS") != std::string::npos) en_bas = true;
  }
  CHECK(en_bas);
}

TEST(web_renderer_opening_a_url_with_a_fragment_paints_another_window) {
  // « OUVRIR #s PEINT UNE AUTRE FENÊTRE QU'OUVRIR SANS » : la propriété
  // observable d'un seul geste (§12.2).
  std::string html = "<body><p>PREMIERE LIGNE</p>";
  for (int i = 0; i < 40; ++i) html += "<p>remplissage</p>";
  html += "<p id=\"fin\">DERNIERE LIGNE</p></body>";
  const std::string url = depose("frag.html", html);

  RendererCore sans;
  const auto a = decode_back(sans.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, url}},
  })));
  RendererCore avec;
  const auto b = decode_back(avec.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, url + "#fin"}},
  })));
  const Grid* ga = first_grid(a);
  const Grid* gb = first_grid(b);
  REQUIRE(ga != nullptr);
  REQUIRE(gb != nullptr);
  CHECK(row_text(*ga, 0) != row_text(*gb, 0));
  CHECK(row_text(*ga, 0).find("PREMIERE LIGNE") != std::string::npos);

  const TabState* st = onglet(avec, 0);
  REQUIRE(st != nullptr);
  CHECK(st->scroll > 0);
  // ET LE FRAGMENT EST CONSOMMÉ : il ne se réapplique pas au prochain
  // redimensionnement, ce qui annulerait tout défilement de l'utilisateur.
  CHECK(!st->pending_fragment.has_value());
}

TEST(web_renderer_an_unknown_fragment_shows_the_top_never_a_blank_page) {
  const std::string url = depose("court.html", "<body><p>SEULE LIGNE</p></body>");
  RendererCore core;
  const auto msgs = decode_back(core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}},
      ToEngine{Navigate{0, url + "#personne"}},
  })));
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 0).find("SEULE LIGNE") != std::string::npos);
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK_EQ(st->scroll, uint32_t(0));
}

TEST(web_renderer_going_back_returns_to_the_previous_page) {
  // DIVERGENCE DÉCLARÉE (rapport de tâche) : le pseudocode du brief
  // n'envoyait AUCUN Credit entre les trois navigations. Sous le
  // protocole du §6.4 (« au plus UNE grille non acquittée par onglet »),
  // la grille de `deux` restait alors bufferisée dans st.pending -- jamais
  // émise -- et la composition de HistoryBack la SUPERSÉDAIT sans jamais
  // pouvoir sortir non plus, faute de crédit : first_grid() rendait
  // nullptr. Même discipline que web_renderer_navigating_again_resets_
  // the_scroll_position (tâche 9 bis) : un Credit après CHAQUE grille
  // reçue, avant le geste suivant.
  const std::string un = depose("hist1.html", "<body><p>PAGE UNE</p></body>");
  const std::string deux = depose("hist2.html", "<body><p>PAGE DEUX</p></body>");
  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, un}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{Navigate{0, deux}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);
  {
    const TabState* st = onglet(core, 0);
    REQUIRE(st != nullptr);
    CHECK_EQ(st->back.size(), size_t(1));
    CHECK_EQ(st->forward.size(), size_t(0));
  }

  (void)core.feed(request_bytes({ToEngine{Credit{0, g2->seq}}}));
  const std::string c = core.feed(request_bytes({ToEngine{HistoryBack{0}}}));
  const auto msgs_c = decode_back(c);
  const Grid* g = first_grid(msgs_c);
  REQUIRE(g != nullptr);
  bool revenu = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    if (row_text(*g, y).find("PAGE UNE") != std::string::npos) revenu = true;
  }
  CHECK(revenu);
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK_EQ(st->back.size(), size_t(0));
  CHECK_EQ(st->forward.size(), size_t(1));
  CHECK(st->url.find("hist1.html") != std::string::npos);
}

TEST(web_renderer_going_back_then_forward_returns_where_it_was) {
  // MÊME DIVERGENCE DÉCLARÉE QUE LE CAS PRÉCÉDENT : un Credit après chaque
  // grille reçue, sans quoi la quatrième grille ne sort jamais.
  const std::string un = depose("aller1.html", "<body><p>PAGE UNE</p></body>");
  const std::string deux = depose("aller2.html", "<body><p>PAGE DEUX</p></body>");
  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, un}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{Navigate{0, deux}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g2->seq}}}));
  const std::string c = core.feed(request_bytes({ToEngine{HistoryBack{0}}}));
  const auto msgs_c = decode_back(c);
  const Grid* g3 = first_grid(msgs_c);
  REQUIRE(g3 != nullptr);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g3->seq}}}));
  const std::string d = core.feed(request_bytes({ToEngine{HistoryForward{0}}}));
  const auto msgs_d = decode_back(d);
  const Grid* g = first_grid(msgs_d);
  REQUIRE(g != nullptr);
  bool revenu = false;
  for (uint16_t y = 0; y < g->rows; ++y) {
    if (row_text(*g, y).find("PAGE DEUX") != std::string::npos) revenu = true;
  }
  CHECK(revenu);
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK_EQ(st->back.size(), size_t(1));
  CHECK_EQ(st->forward.size(), size_t(0));
}

TEST(web_renderer_a_new_navigation_forgets_the_forward_stack) {
  // LE COMPORTEMENT DE TOUS LES NAVIGATEURS, et la seule règle qui empêche
  // « avancer » de mener quelque part que l'utilisateur n'a jamais visité
  // depuis cette page-ci.
  const std::string un = depose("f1.html", "<body><p>UN</p></body>");
  const std::string deux = depose("f2.html", "<body><p>DEUX</p></body>");
  const std::string trois = depose("f3.html", "<body><p>TROIS</p></body>");
  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, un}},
  }));
  (void)core.feed(request_bytes({ToEngine{Navigate{0, deux}}}));
  (void)core.feed(request_bytes({ToEngine{HistoryBack{0}}}));
  CHECK_EQ(onglet(core, 0)->forward.size(), size_t(1));
  (void)core.feed(request_bytes({ToEngine{Navigate{0, trois}}}));
  CHECK_EQ(onglet(core, 0)->forward.size(), size_t(0));
}

TEST(web_renderer_history_on_an_empty_stack_is_ignored_and_opens_no_tab) {
  // §13 : IGNORÉ, le bouton reste dessiné -- l'App n'a pas d'état grisé au
  // J2. Et MÊME GARDE QUE LA BRANCHE Credit : un message pour un onglet
  // jamais ouvert ne doit pas le créer.
  RendererCore core;
  (void)core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}},
      ToEngine{Navigate{0, "data:text/html,<p>seule</p>"}},
  }));
  (void)core.feed(request_bytes({ToEngine{HistoryBack{0}}, ToEngine{HistoryForward{0}}}));
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK(st->page != nullptr);
  CHECK_EQ(st->back.size(), size_t(0));
  CHECK_EQ(st->forward.size(), size_t(0));

  (void)core.feed(request_bytes({ToEngine{HistoryBack{9}}}));
  CHECK(onglet(core, 9) == nullptr);
}

TEST(web_renderer_reports_the_document_title_instead_of_the_constant) {
  const std::string url = depose(
      "titre.html", "<html><head><title>Le titre reel</title></head>"
                    "<body><p>corps</p></body></html>");
  RendererCore core;
  const auto msgs = decode_back(core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, url}},
  })));
  bool vu = false;
  for (const auto& m : msgs) {
    if (const Status* s = std::get_if<Status>(&m)) {
      if (s->title == "Le titre reel") vu = true;
    }
  }
  CHECK(vu);
}

TEST(web_renderer_falls_back_to_the_constant_when_a_page_has_no_title) {
  RendererCore core;
  const auto msgs = decode_back(core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}},
      ToEngine{Navigate{0, "data:text/plain,juste du texte"}},
  })));
  const Status* s = first_status(msgs);
  REQUIRE(s != nullptr);
  CHECK_EQ(s->title, std::string("Navigateur"));
}

TEST(web_renderer_clamps_a_monstrous_title_instead_of_killing_the_daemon) {
  // ⚠️ CE CAS N'EST PAS DE L'HYGIÈNE, C'EST UNE FRONTIÈRE DE CONFIANCE :
  // FromEngineDecoder REFUSE un titre au-delà de kMaxTitleBytes et pose
  // frames_.fail() -- DANS LE DÉMON. Une page hostile de 1 Mio de <title>
  // ferait donc conclure au démon que « ce processus n'est pas celui que
  // j'ai lancé ». Le moteur TRONQUE, sur une frontière UTF-8.
  std::string titre;
  while (titre.size() < 3u * kMaxTitleBytes) titre += "éé";   // deux octets par « é »
  const std::string url =
      depose("gros_titre.html", "<html><head><title>" + titre + "</title></head>"
                                "<body><p>x</p></body></html>");
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, url}},
  }));
  FromEngineDecoder d;
  d.feed(sortie);
  while (d.next()) { /* tout consommer */ }
  CHECK(!d.failed());

  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  REQUIRE(st->last_status.has_value());
  CHECK(st->last_status->title.size() <= kMaxTitleBytes);
  // TRONQUÉ SUR UNE FRONTIÈRE UTF-8 : jamais un demi « é », qui
  // deviendrait U+FFFD dans la barre d'état du bureau.
  CHECK(st->last_status->title.size() % 2 == 0);
}

TEST(web_renderer_refuses_a_link_whose_resolved_url_is_absurdly_long) {
  // MÊME FRONTIÈRE, AUTRE CHAMP : Status::url est borné par kMaxUrlBytes
  // côté démon. Une URL FABRIQUÉE DANS LE MOTEUR (par résolution d'un
  // href) n'a traversé aucun décodeur : c'est ici qu'elle est bornée.
  std::string long_nom(kMaxUrlBytes + 1024, 'a');
  const std::string url =
      depose("long.html", "<body><p><a href=\"" + long_nom + "\">CLIC</a></p></body>");
  RendererCore core;
  const auto msgs = decode_back(core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, url}},
  })));
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g->rows && !trouve; ++y) {
    const size_t i = row_text(*g, y).find("CLIC");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));
  FromEngineDecoder d;
  d.feed(b);
  while (d.next()) { /* tout consommer */ }
  CHECK(!d.failed());
  // NOMMÉE, JAMAIS AVALÉE : la page le DIT, exactement comme la branche
  // Navigate du J1 (renderer.cpp:305).
  //
  // NOMMÉ AVANT DÉRÉFÉRENCEMENT (même divergence déclarée que ci-dessus) :
  // decode_back(b) doit être stocké, jamais passé directement à
  // first_grid() dans la même expression.
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);
  bool dit = false;
  for (uint16_t y = 0; y < g2->rows; ++y) {
    if (row_text(*g2, y).find("URL invalide") != std::string::npos) dit = true;
  }
  CHECK(dit);
}

// ---------------------------------------------------------------------
// TOUR DE CORRECTION 1 -- deux cas nommés par le relecteur.
// ---------------------------------------------------------------------

TEST(web_renderer_reloading_does_not_duplicate_the_history_entry) {
  // DIVERGENCE DÉCLARÉE (voir le commentaire de la branche Navigate,
  // renderer.cpp) : un Navigate vers l'URL DÉJÀ courante -- exactement ce
  // que reload_page() (F5, [Recharger]) envoie -- empilait quand même
  // l'ancienne URL sur `back`. Un rechargement produisait donc un DOUBLON :
  // back.size() == 2 après un seul F5, et un premier HistoryBack ne
  // faisait que RECHARGER LA MÊME PAGE (rien ne bouge à l'écran) --
  // il fallait cliquer < DEUX FOIS pour revenir en arrière.
  const std::string un = depose("reload1.html", "<body><p>PAGE UNE</p></body>");
  const std::string deux = depose("reload2.html", "<body><p>PAGE DEUX</p></body>");
  RendererCore core;
  const std::string a = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 6}}, ToEngine{Navigate{0, un}},
  }));
  const auto msgs_a = decode_back(a);
  const Grid* g1 = first_grid(msgs_a);
  REQUIRE(g1 != nullptr);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string b = core.feed(request_bytes({ToEngine{Navigate{0, deux}}}));
  const auto msgs_b = decode_back(b);
  const Grid* g2 = first_grid(msgs_b);
  REQUIRE(g2 != nullptr);

  // LE RECHARGEMENT : LA MÊME CHAÎNE `deux`, exactement ce que
  // WebApp::reload_page() envoie (browser.cpp) -- jamais une nouvelle URL.
  (void)core.feed(request_bytes({ToEngine{Credit{0, g2->seq}}}));
  const std::string c = core.feed(request_bytes({ToEngine{Navigate{0, deux}}}));
  const auto msgs_c = decode_back(c);
  const Grid* g3 = first_grid(msgs_c);
  REQUIRE(g3 != nullptr);

  {
    const TabState* st = onglet(core, 0);
    REQUIRE(st != nullptr);
    // UN SEUL `un` SUR LA PILE, PAS DEUX : le rechargement de `deux` ne
    // touche pas à l'historique.
    CHECK_EQ(st->back.size(), size_t(1));
  }

  // UN SEUL HistoryBack DOIT SUFFIRE À MONTRER « PAGE UNE » -- pas un
  // second clic sur < qui rattraperait le doublon.
  (void)core.feed(request_bytes({ToEngine{Credit{0, g3->seq}}}));
  const std::string d = core.feed(request_bytes({ToEngine{HistoryBack{0}}}));
  const auto msgs_d = decode_back(d);
  const Grid* g4 = first_grid(msgs_d);
  REQUIRE(g4 != nullptr);
  bool revenu = false;
  for (uint16_t y = 0; y < g4->rows; ++y) {
    if (row_text(*g4, y).find("PAGE UNE") != std::string::npos) revenu = true;
  }
  CHECK(revenu);
  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK_EQ(st->back.size(), size_t(0));
}

TEST(web_renderer_clicking_a_link_after_going_back_forgets_the_forward_stack) {
  // DISCRIMINE LE st.forward.clear() D'activate_link() (le clic sur un
  // lien), DISTINCT DE CELUI DE LA BRANCHE Navigate (déjà discriminé par
  // web_renderer_a_new_navigation_forgets_the_forward_stack) : les deux
  // vivent à deux endroits différents de renderer.cpp, et rien avant ce
  // cas n'exerçait celui-ci. MÊME APPAREILLAGE QUE
  // web_renderer_a_click_on_a_link_navigates_to_it : MouseIn{Press} sur
  // les coordonnées réellement peintes du lien.
  const std::string cible = depose("fwd_cible.html", "<body><p>CIBLE</p></body>");
  (void)cible;
  const std::string page_a = depose(
      "fwd_a.html", "<body><p><a href=\"termos_j2_fwd_cible.html\">SUIVRE</a></p></body>");
  const std::string page_b = depose("fwd_b.html", "<body><p>PAGE B</p></body>");

  RendererCore core;
  const std::string r1 = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 8}}, ToEngine{Navigate{0, page_a}},
  }));
  const auto msgs_1 = decode_back(r1);
  const Grid* g1 = first_grid(msgs_1);
  REQUIRE(g1 != nullptr);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string r2 = core.feed(request_bytes({ToEngine{Navigate{0, page_b}}}));
  const auto msgs_2 = decode_back(r2);
  const Grid* g2 = first_grid(msgs_2);
  REQUIRE(g2 != nullptr);

  // RETOUR SUR page_a : `forward` PORTE DÉSORMAIS page_b.
  (void)core.feed(request_bytes({ToEngine{Credit{0, g2->seq}}}));
  const std::string r3 = core.feed(request_bytes({ToEngine{HistoryBack{0}}}));
  const auto msgs_3 = decode_back(r3);
  const Grid* g3 = first_grid(msgs_3);
  REQUIRE(g3 != nullptr);
  {
    const TabState* st = onglet(core, 0);
    REQUIRE(st != nullptr);
    REQUIRE_EQ(st->forward.size(), size_t(1));
  }

  // LE LIEN, RETROUVÉ DANS LA GRILLE FRAÎCHEMENT REPEINTE (g3, pas g1) :
  // page_a a été rechargée depuis le disque par start_load(), c'est un
  // objet Page neuf.
  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g3->rows && !trouve; ++y) {
    const size_t i = row_text(*g3, y).find("SUIVRE");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g3->seq}}}));
  (void)core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));

  const TabState* apres = onglet(core, 0);
  REQUIRE(apres != nullptr);
  // LE CLIC A OUBLIÉ « AVANCER » : page_b n'a jamais été visitée DEPUIS
  // page_a par ce chemin-ci.
  CHECK_EQ(apres->forward.size(), size_t(0));
}

// ---------------------------------------------------------------------
// TÂCHE 12 -- L'ANGLE MORT DU TOUR DE CORRECTION 1 DE LA TÂCHE 11.
// ---------------------------------------------------------------------

TEST(web_renderer_clicking_a_link_to_the_current_url_does_not_duplicate_the_history_entry) {
  // Le tour de correction 1 de la tâche 11 a câblé same_url() dans la branche
  // Navigate (F5, [Recharger]) et NULLE PART AILLEURS : activate_link()
  // poussait encore INCONDITIONNELLEMENT sur `back`. Un clic sur un lien qui
  // pointe vers l'URL DÉJÀ affichée -- fragment compris -- empilait donc un
  // DOUBLON, et le `<` qui suit RECHARGEAIT LA MÊME PAGE au lieu de revenir :
  // exactement le symptôme que le tour croyait avoir fermé, sur l'autre
  // chemin. Trouvé par la re-revue, non couvert par le correctif.
  const std::string page_a = depose("selflien_a.html", "<body><p>PAGE ALPHA</p></body>");
  const std::string moi = depose(
      "selflien_moi.html",
      "<body><p><a href=\"termos_j2_selflien_moi.html\">MOI MEME</a></p></body>");

  RendererCore core;
  const std::string r1 = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 8}}, ToEngine{Navigate{0, page_a}},
  }));
  // ⚠️ LE VECTEUR EST NOMMÉ, JAMAIS UN TEMPORAIRE : `first_grid()` rend un
  // pointeur DANS le vecteur, et `first_grid(decode_back(r1))` le laisserait
  // pendre dès la fin de l'expression. ASan l'a dit (heap-use-after-free) --
  // c'est le troisième pointeur pendant de ce fichier, même motif que les
  // trois de la tâche 11.
  const auto msgs_1 = decode_back(r1);
  const Grid* g1 = first_grid(msgs_1);
  REQUIRE(g1 != nullptr);

  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  const std::string r2 = core.feed(request_bytes({ToEngine{Navigate{0, moi}}}));
  const auto msgs_2 = decode_back(r2);
  const Grid* g2 = first_grid(msgs_2);
  REQUIRE(g2 != nullptr);
  {
    const TabState* st = onglet(core, 0);
    REQUIRE(st != nullptr);
    REQUIRE_EQ(st->back.size(), size_t(1));
  }

  // LE CLIC SUR LE LIEN QUI POINTE SUR SOI-MÊME, aux coordonnées réellement
  // peintes -- même appareillage que web_renderer_a_click_on_a_link_navigates_to_it.
  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g2->rows && !trouve; ++y) {
    const size_t i = row_text(*g2, y).find("MOI MEME");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g2->seq}}}));
  const std::string rc = core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));

  {
    const TabState* st = onglet(core, 0);
    REQUIRE(st != nullptr);
    // UNE SEULE ENTRÉE, PAS DEUX : le lien ne va nulle part.
    CHECK_EQ(st->back.size(), size_t(1));
  }

  // ET UN SEUL « < » RAMÈNE À PAGE ALPHA -- pas un premier clic qui recharge
  // la même page sans que rien ne bouge à l'écran.
  // LE CRÉDIT D'ABORD : sans lui la fenêtre d'émission reste fermée et le
  // moteur n'a le droit d'envoyer AUCUNE trame, `first_grid()` rendrait
  // nullptr et le cas mesurerait la contrepression, pas l'historique.
  const auto msgs_c = decode_back(rc);
  const Grid* gc = first_grid(msgs_c);
  if (gc != nullptr) (void)core.feed(request_bytes({ToEngine{Credit{0, gc->seq}}}));
  const std::string r3 = core.feed(request_bytes({ToEngine{HistoryBack{0}}}));
  const auto msgs_3 = decode_back(r3);
  const Grid* g3 = first_grid(msgs_3);
  REQUIRE(g3 != nullptr);
  bool revenu = false;
  for (uint16_t y = 0; y < g3->rows; ++y) {
    if (row_text(*g3, y).find("PAGE ALPHA") != std::string::npos) revenu = true;
  }
  CHECK(revenu);
}

TEST(web_renderer_clicking_a_fragment_link_to_a_different_anchor_still_pushes_history) {
  // LA MOITIÉ QUI NE DOIT PAS BOUGER : same_url() compare AUSSI le fragment,
  // donc un lien vers une ANCRE DIFFÉRENTE du même document reste une VRAIE
  // entrée d'historique (§12.2 de la spec du jalon : « Un lien qui ne diffère
  // de l'URL courante QUE par son fragment... empile une entrée
  // d'historique »). Sans ce cas, une garde trop large -- same_document() au
  // lieu de same_url() -- passerait inaperçue.
  const std::string frag = depose(
      "fraglien.html",
      "<body><p><a href=\"#bas\">ALLER EN BAS</a></p>"
      "<p id=\"bas\">LE BAS</p></body>");

  RendererCore core;
  const std::string r1 = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 8}}, ToEngine{Navigate{0, frag}},
  }));
  const auto msgs_1 = decode_back(r1);
  const Grid* g1 = first_grid(msgs_1);
  REQUIRE(g1 != nullptr);

  uint16_t cx = 0, cy = 0;
  bool trouve = false;
  for (uint16_t y = 0; y < g1->rows && !trouve; ++y) {
    const size_t i = row_text(*g1, y).find("ALLER EN BAS");
    if (i == std::string::npos) continue;
    cx = static_cast<uint16_t>(i);
    cy = y;
    trouve = true;
  }
  REQUIRE(trouve);
  (void)core.feed(request_bytes({ToEngine{Credit{0, g1->seq}}}));
  (void)core.feed(request_bytes({ToEngine{MouseIn{
      0, 1, static_cast<uint8_t>(MouseAction::Press), 0, cx, cy, 0}}}));

  const TabState* st = onglet(core, 0);
  REQUIRE(st != nullptr);
  CHECK_EQ(st->back.size(), size_t(1));
}
