#include "apps/browser/browser.hpp"

#include <fcntl.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <string>

#include "harness.hpp"
#include "render/surface.hpp"
#include "web/loader/loader.hpp"
#include "web/wire/wire.hpp"

using namespace sshos;

namespace {

struct FakeHost : Host {
  std::string title;
  int invalidations = 0;
  uint64_t next_token = 1;
  std::vector<pid_t> children;
  std::vector<uint64_t> unwatched;
  int close_requests = 0;

  void set_title(std::string t) override { title = std::move(t); }
  void request_close() override { ++close_requests; }
  void invalidate() override { ++invalidations; }
  // LE DESCRIPTEUR SURVEILLÉ, retenu pour les cas qui doivent lui
  // substituer autre chose (dup2) une fois l'attache faite.
  int watched_fd = -1;
  uint64_t watch(int fd, uint32_t) override {
    watched_fd = fd;
    return next_token++;
  }
  void unwatch(uint64_t t) override { unwatched.push_back(t); }
  void watch_child(pid_t p) override { children.push_back(p); }
};

// Le bout du tuyau que le TEST tient. Le WebApp reçoit l'autre.
struct FauxMoteur {
  Fd nous;

  std::function<EngineProc()> launcher() {
    return [this] {
      int sv[2] = {-1, -1};
      if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) return EngineProc{};
      nous.reset(sv[0]);
      EngineProc p;
      p.pid = 0;   // aucun processus : rien à récolter, rien à surveiller
      p.sock.reset(sv[1]);
      return p;
    };
  }

  // Tout ce que l'App nous a envoyé, décodé.
  std::vector<web::ToEngine> received() {
    std::vector<web::ToEngine> out;
    web::ToEngineDecoder d;
    char buf[64 * 1024];
    ::fcntl(nous.get(), F_SETFL, O_NONBLOCK);
    for (;;) {
      const ssize_t n = ::read(nous.get(), buf, sizeof buf);
      if (n <= 0) break;
      d.feed(std::string_view(buf, static_cast<size_t>(n)));
    }
    while (const auto m = d.next()) out.push_back(*m);
    return out;
  }

  void send(const web::FromEngine& m) {
    const std::string s = web::encode(m);
    size_t off = 0;
    while (off < s.size()) {
      const ssize_t n = ::write(nous.get(), s.data() + off, s.size() - off);
      if (n <= 0) return;
      off += static_cast<size_t>(n);
    }
  }
};

template <class T>
int count_of(const std::vector<web::ToEngine>& v) {
  int n = 0;
  for (const auto& m : v) {
    if (std::get_if<T>(&m) != nullptr) ++n;
  }
  return n;
}

web::Grid grid_saying(uint16_t cols, uint16_t rows, uint16_t y, std::string_view row_text) {
  web::Grid g;
  g.tab = 0;
  g.seq = 1;
  g.cols = cols;
  g.rows = rows;
  web::WireRow r;
  r.y = y;
  for (char c : row_text) {
    r.runs.push_back(web::WireRun{static_cast<char32_t>(c), Color::def(), Color::def(), 0, 1});
  }
  g.rows_data.push_back(std::move(r));
  return g;
}

web::Status status_echoing(uint32_t in_seq) {
  web::Status s;
  s.tab = 0;
  s.in_seq = in_seq;
  return s;
}

// L'HORLOGE DE TEST (tache 11) : PAS de sommeil reel de dix secondes --
// `advance()` avance un compteur, jamais l'horloge de la machine. Meme
// motif que FakePlatform (tests/test_update_service.cpp) : un membre
// mutable qu'on avance a la main, passe par reference (`std::ref`) au
// `std::function` que WebApp attend.
struct FakeClock {
  std::chrono::steady_clock::duration ecoule{};

  std::chrono::steady_clock::time_point operator()() const {
    return std::chrono::steady_clock::time_point(ecoule);
  }

  void advance(std::chrono::milliseconds ms) { ecoule += ms; }
};

// LA COLONNE OU UN MOT APPARAIT DANS UNE RANGEE PEINTE, OU -1. Cherche par
// LE TEXTE, jamais par un index de bouton suppose : trouve par la campagne
// de mutation de la tache 11 (M13) -- un test qui clique
// button_rect_for_tests(1) sans jamais VERIFIER que ce qui s'y trouve
// s'appelle bien « Arreter » ne remarque pas un libelle permute avec
// « Attendre » tant que l'ORDRE DES INDEX reste correct. Chercher le mot
// lui-meme ferme ce trou.
int text_x(const Surface& s, int y, const std::string& mot) {
  const auto pos = s.text_row(y).find(mot);
  return pos == std::string::npos ? -1 : static_cast<int>(pos);
}

}  // namespace

TEST(browser_opens_a_tab_and_announces_its_viewport_on_attach) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{100, 36});

  const auto vus = m.received();
  CHECK_EQ(count_of<web::Open>(vus), 1);
  CHECK(count_of<web::Viewport>(vus) >= 1);
  CHECK_EQ(host.title, std::string("Navigateur"));

  // LE VIEWPORT ANNONCÉ EST CELUI DE LA ZONE DE CONTENU, PAS DE LA FENÊTRE.
  // Le chrome appartient à l'App (§6.5) : une page qui croirait disposer des
  // 36 rangées peindrait sous la ligne d'état, et le décalage ne se
  // rattraperait jamais.
  for (const auto& msg : vus) {
    if (const auto* v = std::get_if<web::Viewport>(&msg)) {
      CHECK(v->rows < 36);
      CHECK_EQ(v->cols, 100);
    }
  }
}

TEST(browser_forwards_a_keystroke_to_the_engine) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  (void)m.received();

  KeyEvent k;
  k.key = Key::Char;
  k.ch = U'z';
  app.on_key(k);

  const auto vus = m.received();
  REQUIRE_EQ(count_of<web::KeyIn>(vus), 1);
}

TEST(browser_input_sequence_numbers_strictly_increase) {
  // `in_seq` EST LE SEUL MOYEN de distinguer « le moteur travaille » -- ce qui
  // est son droit -- de « le moteur ne répond plus aux gestes », qui ne l'est
  // pas. Un compteur qui ne bouge pas rend la bande d'attente (tâche 11)
  // impossible à déclencher.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  (void)m.received();

  KeyEvent k;
  k.key = Key::Char;
  k.ch = U'a';
  app.on_key(k);
  app.on_key(k);
  app.on_key(k);

  const auto vus = m.received();
  uint32_t precedent = 0;
  int vus_key = 0;
  for (const auto& msg : vus) {
    if (const auto* ki = std::get_if<web::KeyIn>(&msg)) {
      CHECK(ki->in_seq > precedent);
      precedent = ki->in_seq;
      ++vus_key;
    }
  }
  CHECK_EQ(vus_key, 3);
}

TEST(browser_paints_the_grid_it_received) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  m.send(web::FromEngine{grid_saying(40, 8, 0, "bonjour le monde")});
  CHECK_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);

  Surface s(40, 10);
  app.render(s.root());

  // LA LIGNE 0 EST LE CHROME, pas la page : la grille commence en dessous.
  bool trouve = false;
  for (int y = 0; y < 10; ++y) {
    if (s.text_row(y).find("bonjour le monde") != std::string::npos) {
      CHECK(y >= 1);
      trouve = true;
    }
  }
  CHECK(trouve);
}

TEST(browser_never_lets_a_page_paint_over_the_chrome) {
  // STRUCTURELLEMENT IMPOSSIBLE, et c'est le point du §6.5 : le blit se fait
  // dans v.sub(content_rect), donc une grille plus haute que la zone de
  // contenu est CLIPPÉE, pas débordante. Une page hostile ne peut pas
  // repeindre la barre d'URL pour maquiller son adresse.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  // Une grille qui prétend faire 10 rangées de haut alors que la zone de
  // contenu en fait moins, et qui écrit sur toutes.
  web::Grid g;
  g.tab = 0; g.seq = 1; g.cols = 40; g.rows = 10;
  for (uint16_t y = 0; y < 10; ++y) {
    web::WireRow r;
    r.y = y;
    r.runs.push_back(web::WireRun{U'X', Color::def(), Color::def(), 0, 40});
    g.rows_data.push_back(std::move(r));
  }
  m.send(web::FromEngine{g});
  (void)app.on_io(1, EPOLLIN);

  Surface s(40, 10);
  app.render(s.root());
  CHECK(s.text_row(0).find("XXXX") == std::string::npos);
}

TEST(browser_closes_the_source_when_the_engine_hangs_up) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  m.nous.reset();  // le moteur ferme son bout
  CHECK(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed);
}

TEST(browser_stops_asking_for_wakeups_even_when_the_credit_cannot_be_sent) {
  // LA BOUCLE ACTIVE, ET CE QUI LA DÉCLENCHERAIT. refresh_delay_ms() prend le
  // MINIMUM sur toutes les fenêtres : un ack_due_ qui ne retombe pas fait
  // tourner le démon ENTIER à un réveil par milliseconde. Ici le moteur est
  // mort avant qu'on rende la main, donc l'envoi ne peut pas aboutir -- et
  // refresh_ms() doit RETOMBER À -1 quand même.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  web::Grid g = grid_saying(40, 8, 0, "salut");
  g.seq = 3;
  m.send(web::FromEngine{g});
  (void)app.on_io(1, EPOLLIN);
  Surface s(40, 10);
  app.render(s.root());
  REQUIRE_EQ(app.refresh_ms(), 1);

  m.nous.reset();     // le moteur disparaît, l'envoi ne peut plus aboutir
  app.on_refresh();
  CHECK_EQ(app.refresh_ms(), -1);
}

TEST(browser_does_not_ask_the_daemon_to_wake_it_when_nothing_is_pending) {
  // AU REPOS, refresh_ms() DOIT RENDRE -1. Le fond d'écran du bureau se
  // rafraîchit déjà une fois par seconde ; un navigateur qui demanderait un
  // réveil périodique pour rien ferait tourner le démon à vide, et le
  // critère 6 du §14.5 le mesure à la sonde.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  CHECK_EQ(app.refresh_ms(), -1);
}

TEST(browser_min_size_keeps_the_viewport_above_the_layout_budget_floor) {
  // DEUX CONSTANTES DE COUCHES DIFFERENTES TIENNENT ENSEMBLE UN BUDGET DU
  // §14.3, ET AUCUNE NE NOMMAIT L'AUTRE (revue finale, N1). La marge de
  // `Loader::kMaxFileBytes` -- 8 Mio, choisie pour qu'un « Stop » aboutisse
  // en moins de 100 ms -- suppose un viewport d'au moins
  // `Loader::kMinLayoutCols` colonnes. Plus le viewport est etroit, plus
  // `layout()` produit de rangees pour le meme document, et c'est la
  // croissance de `rows_` qui domine le pire intervalle. Mesure a 8 Mio,
  // dix passes : 2,9 a 40,8 ms a 24 colonnes, 43,2 a 126,9 ms a 10, et
  // 109,1 a 254,8 ms a 5 -- le budget est franchi bien avant que la fenetre
  // ne devienne inutilisable pour d'autres raisons.
  //
  // CE CAS EST LA LIAISON. Abaisser `WebApp::min_size()` sans revenir sur
  // `kMaxFileBytes` casserait le §14.3 EN SILENCE ; ici, ca rougit.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);

  const Size plancher = app.min_size();
  CHECK(plancher.w >= static_cast<int>(web::Loader::kMinLayoutCols));

  // ET LA CHAINE ENTIERE, PAS SEULEMENT LA CONSTANTE : c'est le VIEWPORT
  // annonce au moteur qui decide de la largeur de mise en page, et il vient
  // de content_rect(), pas de min_size() directement.
  (void)m.received();
  app.on_resize(plancher);
  CHECK(app.content_rect_for_tests().w >= static_cast<int>(web::Loader::kMinLayoutCols));

  bool vu_viewport = false;
  for (const auto& msg : m.received()) {
    if (const auto* v = std::get_if<web::Viewport>(&msg)) {
      vu_viewport = true;
      CHECK(v->cols >= web::Loader::kMinLayoutCols);
    }
  }
  CHECK(vu_viewport);   // sans lui, la boucle ci-dessus ne prouverait rien
}

TEST(browser_credits_only_after_the_frame_has_been_composed) {
  // LE CRÉDIT N'EST PAS ÉMIS À LA RÉCEPTION, et c'est tout le mécanisme.
  // L'émettre à la réception calerait la cadence sur la vitesse du MOTEUR ;
  // l'émettre après composition la cale sur le plus lent des trois -- le
  // moteur, le FrameClock à 33 ms, et le débit réel du lien SSH.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  web::Grid g = grid_saying(40, 8, 0, "salut");
  g.seq = 5;
  m.send(web::FromEngine{g});
  (void)app.on_io(1, EPOLLIN);
  CHECK_EQ(count_of<web::Credit>(m.received()), 0);   // reçue, pas encore peinte

  Surface s(40, 10);
  app.render(s.root());
  // render() N'ÉCRIT RIEN. Le §6.4 le pose comme une règle, et c'est la même
  // qui garde le démon vivant : render() ne touche ni au disque ni au réseau.
  CHECK_EQ(count_of<web::Credit>(m.received()), 0);
  CHECK_EQ(app.refresh_ms(), 1);                // un acquittement est dû

  app.on_refresh();
  const auto vus = m.received();
  REQUIRE_EQ(count_of<web::Credit>(vus), 1);
  for (const auto& msg : vus) {
    if (const auto* c = std::get_if<web::Credit>(&msg)) CHECK_EQ(c->seq, 5u);
  }
  CHECK_EQ(app.refresh_ms(), -1);               // et plus rien à faire
}

TEST(browser_never_credits_the_same_grid_twice_and_asks_for_no_further_wakeup) {
  // LE DÉFAUT (revue finale du jalon 1, C1 de la tranche 3) : render()
  // reposait `ack_due_ = grid_.seq` INCONDITIONNELLEMENT, et `have_grid_`
  // ne redevient JAMAIS faux (§7, pas d'écran blanc). La boucle se
  // refermait à l'intérieur du démon -- armer, réveil, render, ré-armer --
  // et le bureau ENTIER tournait à 30 Hz pour toujours, y compris APRÈS un
  // `kill -9` du moteur. C'est l'état exact que le critère 6 du §14.5 est
  // censé interdire.
  //
  // AUCUN CAS DE LA SUITE N'APPELAIT render() DEUX FOIS SUR LA MÊME
  // GRILLE : c'est tout ce qu'il fallait pour le voir.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  web::Grid g = grid_saying(40, 8, 0, "salut");
  g.seq = 5;
  m.send(web::FromEngine{g});
  (void)app.on_io(1, EPOLLIN);

  Surface s(40, 10);
  app.render(s.root());
  REQUIRE_EQ(app.refresh_ms(), 1);
  app.on_refresh();
  REQUIRE_EQ(count_of<web::Credit>(m.received()), 1);
  REQUIRE_EQ(app.refresh_ms(), -1);

  // LA MÊME GRILLE, RECOMPOSÉE : le démon repeint sa trame trente fois par
  // seconde tant que quoi que ce soit d'autre bouge à l'écran.
  for (int i = 0; i < 5; ++i) {
    app.render(s.root());
    CHECK_EQ(app.refresh_ms(), -1);
  }
  app.on_refresh();
  CHECK_EQ(count_of<web::Credit>(m.received()), 0);

  // UNE GRILLE NEUVE, ELLE, REDEMANDE BIEN SON CRÉDIT -- sans quoi ce
  // correctif figerait le navigateur après une trame.
  web::Grid g2 = grid_saying(40, 8, 0, "encore");
  g2.seq = 6;
  m.send(web::FromEngine{g2});
  (void)app.on_io(1, EPOLLIN);
  app.render(s.root());
  CHECK_EQ(app.refresh_ms(), 1);
  app.on_refresh();
  const auto vus = m.received();
  REQUIRE_EQ(count_of<web::Credit>(vus), 1);
  for (const auto& msg : vus) {
    if (const auto* c = std::get_if<web::Credit>(&msg)) CHECK_EQ(c->seq, 6u);
  }
}

TEST(browser_credits_the_first_grid_of_a_restarted_engine_even_at_the_same_seq) {
  // LE PIÈGE DU CORRECTIF CI-DESSUS, et il est réel : un moteur neuf repart
  // de `seq = 1`. Si acked_seq_ survivait au redémarrage, la toute première
  // grille du moteur neuf pourrait porter un numéro DÉJÀ crédité -- elle ne
  // serait jamais acquittée, et le navigateur se figerait après une trame,
  // définitivement. start_engine() remet donc acked_seq_ à zéro, à côté de
  // served_ et last_progress_, pour exactement la même raison.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  web::Grid g = grid_saying(40, 8, 0, "premier moteur");
  g.seq = 1;
  m.send(web::FromEngine{g});
  (void)app.on_io(1, EPOLLIN);
  Surface s(40, 10);
  app.render(s.root());
  app.on_refresh();
  REQUIRE_EQ(count_of<web::Credit>(m.received()), 1);

  // LE MOTEUR MEURT, PUIS REDÉMARRE -- par le SEUL chemin qui existe : le
  // clic sur [Recharger] de la bande d'erreur.
  m.nous.reset();
  REQUIRE(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed);
  app.render(s.root());
  const Rect r = app.band_for_tests().button_rect_for_tests(0);
  REQUIRE(r.w > 0);
  app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  (void)m.received();

  // LE MOTEUR NEUF ÉMET SA PREMIÈRE GRILLE : elle porte AUSSI le numéro 1.
  web::Grid g2 = grid_saying(40, 8, 0, "second moteur");
  g2.seq = 1;
  m.send(web::FromEngine{g2});
  (void)app.on_io(2, EPOLLIN);
  app.render(s.root());
  CHECK_EQ(app.refresh_ms(), 1);
  app.on_refresh();
  CHECK_EQ(count_of<web::Credit>(m.received()), 1);
}

TEST(browser_does_not_credit_a_frame_it_never_painted) {
  // Une grille reçue mais jamais peinte -- fenêtre minimisée, fenêtre
  // recouverte -- ne rend AUCUN crédit. C'est ce qui empêche le moteur de
  // repeindre dans le vide pour une fenêtre que personne ne regarde.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  web::Grid g = grid_saying(40, 8, 0, "salut");
  g.seq = 9;
  m.send(web::FromEngine{g});
  (void)app.on_io(1, EPOLLIN);

  app.on_refresh();   // réveil sans peinture préalable
  CHECK_EQ(count_of<web::Credit>(m.received()), 0);
  CHECK_EQ(app.refresh_ms(), -1);
}

TEST(browser_credits_the_newest_frame_when_several_arrived_before_a_paint) {
  // Deux grilles avant une seule peinture : c'est la SECONDE qui est peinte,
  // donc la seconde qu'on acquitte. Acquitter la première laisserait le
  // moteur croire que la seconde attend encore -- et il ne renverrait plus
  // rien.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  web::Grid a = grid_saying(40, 8, 0, "un");
  a.seq = 1;
  web::Grid b = grid_saying(40, 8, 0, "two_labels");
  b.seq = 2;
  m.send(web::FromEngine{a});
  m.send(web::FromEngine{b});
  (void)app.on_io(1, EPOLLIN);

  Surface s(40, 10);
  app.render(s.root());
  app.on_refresh();

  const auto vus = m.received();
  REQUIRE_EQ(count_of<web::Credit>(vus), 1);
  for (const auto& msg : vus) {
    if (const auto* c = std::get_if<web::Credit>(&msg)) CHECK_EQ(c->seq, 2u);
  }
}

// AJOUTÉ ICI, PAS DANS LE PLAN : aucun des trois cas ci-dessus n'exerce le
// scénario exact du défaut de la tâche 3 -- une grille PLUS RÉCENTE arrive
// APRÈS le render() qui a peint et posé l'acquittement, mais AVANT
// l'on_refresh() qui l'émet. Sans la capture au moment de la peinture
// (ack_due_ = grid_.seq dans render(), jamais dans on_io()), on_refresh()
// créditerait cette grille plus récente -- jamais peinte -- au lieu de
// celle réellement à l'écran.
TEST(browser_credits_the_number_it_painted_even_if_a_newer_frame_arrived_since) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  web::Grid g1 = grid_saying(40, 8, 0, "un");
  g1.seq = 7;
  m.send(web::FromEngine{g1});
  (void)app.on_io(1, EPOLLIN);

  Surface s(40, 10);
  app.render(s.root());   // peint g1 (seq=7), pose l'acquittement à 7

  web::Grid g2 = grid_saying(40, 8, 0, "deux");
  g2.seq = 8;
  m.send(web::FromEngine{g2});
  (void)app.on_io(1, EPOLLIN);   // grid_ devient g2, SANS repeindre

  app.on_refresh();
  const auto vus = m.received();
  REQUIRE_EQ(count_of<web::Credit>(vus), 1);
  for (const auto& msg : vus) {
    if (const auto* c = std::get_if<web::Credit>(&msg)) CHECK_EQ(c->seq, 7u);
  }
}

// TROUVÉES PAR LA CAMPAGNE DE MUTATION DE CETTE TÂCHE, PAS DANS LE PLAN : les
// six cas qui suivent. Chacun tue une survivante précise -- voir
// task-3-report.md pour la correspondance.

TEST(browser_on_refresh_sends_nothing_when_no_ack_is_due) {
  // M4 : sans la garde `if (!ack_due_) return;`, on_refresh() enverrait un
  // Credit à chaque appel, même hors de propos -- ce que Session ne fait
  // jamais en production (elle n'appelle on_refresh() que quand
  // refresh_ms() >= 0), mais qu'un test peut appeler directement.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  app.on_refresh();
  CHECK(m.received().empty());
}

TEST(browser_on_mouse_ignores_a_click_outside_the_content_area) {
  // M8 : sans la garde `if (!c.contains(m.x, m.y)) return;`, un clic sur le
  // chrome (rangée 0, la barre d'URL) serait transmis au moteur comme un
  // geste dans la page -- exactement ce que le chrome doit interdire (§6.5),
  // même si son clic n'est pas encore instrumenté (tâche 10).
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  MouseEvent ev;
  ev.action = MouseAction::Press;
  ev.x = 5;
  ev.y = 0;   // la barre d'URL, pas la zone de contenu
  app.on_mouse(ev);

  CHECK_EQ(count_of<web::MouseIn>(m.received()), 0);
}

TEST(browser_reserves_an_extra_row_for_the_error_band_once_the_engine_is_gone) {
  // M10 : content_rect() doit réserver une rangée de plus dès que error_
  // n'est plus vide -- la bande d'erreur de la tâche 5 n'existe pas encore,
  // mais la géométrie qui lui fera de la place existe déjà, et c'est elle
  // qu'on vérifie ici : sans elle, la dernière rangée de contenu déborderait
  // sur la ligne d'état une fois le moteur mort.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  // Rangée 7 : la dernière que la zone de contenu porte tant que le moteur
  // vit (bas=1 : hauteur de contenu 10-1-1=8, rangées locales 0..7).
  m.send(web::FromEngine{grid_saying(40, 8, 7, "derniere rangee")});
  CHECK_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);

  Surface avant(40, 10);
  app.render(avant.root());
  bool trouve_avant = false;
  for (int y = 0; y < 10; ++y) {
    if (avant.text_row(y).find("derniere rangee") != std::string::npos) trouve_avant = true;
  }
  CHECK(trouve_avant);

  m.nous.reset();  // le moteur disparaît : error_ devient non vide
  CHECK(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed);

  Surface apres(40, 10);
  app.render(apres.root());
  bool trouve_apres = false;
  for (int y = 0; y < 10; ++y) {
    if (apres.text_row(y).find("derniere rangee") != std::string::npos) trouve_apres = true;
  }
  CHECK(!trouve_apres);
}

TEST(browser_treats_output_overflow_as_the_engine_no_longer_reading) {
  // M11 : sans la vérification `take_overflow()`, un débordement de out_
  // resterait silencieux -- exactement le défaut que le commentaire de
  // pump_out() qualifie de mort fonctionnelle. On ne lit JAMAIS m.received()
  // ici : le tampon noyau du socketpair se remplit, puis out_ (plafonné à
  // 256 Kio) déborde à son tour.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  (void)m.received();

  KeyEvent k;
  k.key = Key::Char;
  k.ch = U'x';
  // 40000 messages a 20 octets ~ 780 Kio : le tampon noyau du socketpair
  // (~208 Kio, mesure ici) plus le plafond de out_ (256 Kio) tiennent large
  // en dessous -- marge genereuse sans gonfler inutilement le temps du cas
  // sous ASan.
  for (int i = 0; i < 40000; ++i) app.on_key(k);

  Surface s(80, 24);
  app.render(s.root());
  CHECK(s.text_row(23).find("le moteur ne lit plus") != std::string::npos);
}

// RONDE DE CORRECTION 2 : le débordement de out_ est déclaré « une mort,
// fonctionnellement » par le commentaire de pump_out(), mais ne retirait
// pas la surveillance -- seul des trois autres chemins de mort (félon,
// EPOLLHUP/ERR, fin de l'enfant) le faisait. Un jeton laissé enregistré
// dans un epoll DE NIVEAU, face à un moteur qui n'a jamais raccroché,
// aurait continué de signaler EPOLLIN/EPOLLOUT indéfiniment.
TEST(browser_unwatches_the_engine_when_output_overflows) {
  // PAS `unwatched.size() == 1` : rearm() retire et repose deja un jeton,
  // LEGITIMEMENT, des que want_write bascule pendant l'inondation (c'est
  // le fonctionnement normal, sans rapport avec la mort du moteur) -- ce
  // n'est donc PAS un compte fiable ici. Ce qui l'est : le DERNIER jeton
  // emis par watch() est forcement celui que pump_out() surveillait au
  // moment du debordement (rearm() n'en emet plus aucun une fois
  // l'erreur posee, puisque le debordement fait rendre la main avant),
  // et il doit apparaitre en dernier dans `unwatched`, puis se
  // comporter comme neutre.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  (void)m.received();

  KeyEvent k;
  k.key = Key::Char;
  k.ch = U'x';
  for (int i = 0; i < 40000; ++i) app.on_key(k);

  const uint64_t dernier = host.next_token - 1;
  REQUIRE(!host.unwatched.empty());
  CHECK_EQ(host.unwatched.back(), dernier);
  CHECK(app.on_io(dernier, EPOLLIN) == IoStatus::Ok);
}

TEST(browser_never_talks_to_an_engine_whose_launch_failed) {
  // M13 : sans la garde `if (error_.empty())`, attach() enverrait Open et
  // Navigate même quand start_engine() a déjà constaté un échec. Le lanceur
  // ci-dessous rend délibérément un socket VALIDE à côté d'une erreur --
  // incohérent pour un vrai lanceur, mais c'est le seul moyen d'observer la
  // différence : un socket invalide ferait déjà taire send() tout seul
  // (garde séparée), ce qui masquerait cette garde-ci.
  Fd nous;
  auto lanceur = [&nous] {
    int sv[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) return EngineProc{};
    nous.reset(sv[0]);
    EngineProc p;
    p.pid = 0;
    p.error = "echec simule";   // ok() rend donc faux malgre un socket valide
    p.sock.reset(sv[1]);
    return p;
  };
  WebApp app(lanceur);
  FakeHost host;
  app.attach(host);

  web::ToEngineDecoder d;
  char buf[64 * 1024];
  ::fcntl(nous.get(), F_SETFL, O_NONBLOCK);
  ssize_t n = ::read(nous.get(), buf, sizeof buf);
  CHECK(n <= 0);   // rien n'a ete envoye : EAGAIN ou EOF, jamais un message
}

TEST(browser_keeps_the_first_error_when_a_second_one_arrives) {
  // M14 : TRAITEMENT IDEMPOTENT (§7) -- on_child_exit et l'EOF arrivent dans
  // un ordre non garanti. Celui qui pose le message en premier gagne ; le
  // second ne doit rien défaire.
  //
  // REVU EN RONDE DE CORRECTION 1 : ce cas datait d'avant drop_source().
  // Depuis, un second appel à on_io() AVEC L'ANCIEN JETON ne peut plus
  // jamais atteindre la branche EPOLLHUP du tout -- token_ vaut déjà 0
  // (drop_source() l'a remis à neutre dès la détection félonne), donc
  // `token != token_` rejette l'appel avant même d'y regarder. C'est une
  // protection PLUS EN AMONT et STRICTEMENT PLUS FORTE que le garde
  // `if (error_.empty())` que ce cas visait à l'origine : ce dernier devient
  // inatteignable par construction pour un jeton périmé, donc équivalent à
  // toute mutation qui le retirerait -- voir
  // browser_unwatch_is_idempotent_when_hangup_arrives_before_child_exit et
  // ..._when_child_exit_arrives_before_hangup pour l'idempotence qui compte
  // réellement désormais (on_child_exit face à l'EOF, le seul couple qui
  // puisse encore courir l'un contre l'autre).
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  std::string faux;
  faux += static_cast<char>(0xEE);
  faux += std::string(4, '\0');
  const ssize_t sent = ::write(m.nous.get(), faux.data(), faux.size());
  (void)sent;
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Closed, true);

  // Rejeté par `token != token_`, pas par une seconde évaluation de la
  // branche EPOLLHUP : le jeton est déjà neutre.
  CHECK_EQ(app.on_io(1, EPOLLHUP) == IoStatus::Ok, true);

  Surface s(40, 10);
  app.render(s.root());
  CHECK(s.text_row(9).find("n'importe quoi") != std::string::npos);
}

// TROUVES PAR LA REVUE (ronde de correction 1), PAS PAR MOI : IoStatus::Closed
// ne retirait rien tout seul -- la promesse d'app.hpp (« Closed veut dire
// cette source est morte : l'hote retire la surveillance ») n'etait
// implementee NULLE PART. Sans drop_source(), un moteur mort resterait
// enregistre dans l'epoll DE NIVEAU du demon, ou EPOLLHUP est signale quel
// que soit le masque : le demon tournerait alors a 100% d'un coeur, en
// silence, tant que la fenetre reste ouverte -- exactement le danger que le
// demon documente deja pour son propre socket client (drop_client()).

TEST(browser_unwatches_the_engine_when_it_hangs_up) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  m.nous.reset();  // le moteur ferme son bout
  CHECK(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed);
  REQUIRE_EQ(host.unwatched.size(), static_cast<size_t>(1));
  CHECK_EQ(host.unwatched[0], static_cast<uint64_t>(1));
}

TEST(browser_unwatches_the_engine_when_it_sends_garbage) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  std::string faux;
  faux += static_cast<char>(0xEE);
  faux += std::string(4, '\0');
  const ssize_t sent = ::write(m.nous.get(), faux.data(), faux.size());
  (void)sent;
  CHECK(app.on_io(1, EPOLLIN) == IoStatus::Closed);
  REQUIRE_EQ(host.unwatched.size(), static_cast<size_t>(1));
  CHECK_EQ(host.unwatched[0], static_cast<uint64_t>(1));
}

TEST(browser_unwatches_the_engine_when_the_child_exits_alone) {
  // SANS AUCUN EPOLLHUP PREALABLE : Session recolte les enfants par un
  // canal totalement separe de l'epoll de ce descripteur (SIGCHLD, pas
  // EPOLLHUP), donc on_child_exit() doit lui aussi retirer la surveillance.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  app.on_child_exit(0);
  REQUIRE_EQ(host.unwatched.size(), static_cast<size_t>(1));
  CHECK_EQ(host.unwatched[0], static_cast<uint64_t>(1));
}

TEST(browser_unwatch_is_idempotent_when_hangup_arrives_before_child_exit) {
  // L'IDEMPOTENCE QUI COMPTE : on_child_exit et l'EOF arrivent dans un ordre
  // NON GARANTI (§7). Ici l'EOF d'abord : un seul retrait doit etre
  // enregistre malgre les deux signaux, et le message garde celui du
  // premier arrive.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  m.nous.reset();
  CHECK(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed);
  app.on_child_exit(0);

  CHECK_EQ(host.unwatched.size(), static_cast<size_t>(1));
  Surface s(40, 10);
  app.render(s.root());
  CHECK(s.text_row(9).find("le moteur s'est arrete") != std::string::npos);
}

// LA MORT DU MOTEUR (tâche 5) : la fenêtre reste, la dernière grille peinte
// reste, une bande d'une ligne apparaît avec [Recharger], et RIEN ne relance
// tout seul. Cinq cas dictés par le plan, plus un trouvé par moi (pas dans
// le plan) : la moitié « borne le stérile » du budget n'était exercée par
// aucun des cinq -- un morceau juste, branché sur rien, le défaut signature
// de ce projet (§9 bis de docs/REPRISE.md).

TEST(browser_keeps_the_last_painted_grid_when_the_engine_dies) {
  // PAS D'ÉCRAN BLANC : un écran blanc est indiscernable d'une page vide.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  m.send(web::FromEngine{grid_saying(40, 8, 0, "bonjour le monde")});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);

  Surface avant(40, 10);
  app.render(avant.root());
  bool trouve_avant = false;
  for (int y = 0; y < 10; ++y) {
    if (avant.text_row(y).find("bonjour le monde") != std::string::npos) trouve_avant = true;
  }
  REQUIRE(trouve_avant);

  m.nous.reset();   // le moteur meurt
  REQUIRE_EQ(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);

  Surface apres(40, 10);
  app.render(apres.root());
  bool trouve_apres = false;
  for (int y = 0; y < 10; ++y) {
    if (apres.text_row(y).find("bonjour le monde") != std::string::npos) trouve_apres = true;
  }
  CHECK(trouve_apres);
}

TEST(browser_shows_a_band_naming_the_dead_engine) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  m.nous.reset();
  REQUIRE_EQ(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);

  Surface s(40, 10);
  app.render(s.root());
  const std::string bande = s.text_row(8);   // v.h() - 2 : la rangée de la bande
  CHECK(bande.find("le moteur s'est arrete") != std::string::npos);
  CHECK(bande.find("Recharger") != std::string::npos);
}

TEST(browser_stops_reading_a_felon_engine_instead_of_draining_it_forever) {
  // LE DÉFAUT (revue finale du jalon 1, C1) : la boucle de lecture d'on_io()
  // ne consultait jamais dec_.failed(). Un moteur compromis par la page
  // qu'il vient de digérer (§6.1 de la spec, point 3) qui écrit SANS FIN ne
  // rend jamais EAGAIN : le démon ne revenait plus JAMAIS à son epoll --
  // plus un terminal servi, plus une touche traitée, 100 % d'un cœur, et
  // 4,0 Gio jetés en 3 s APRÈS que le décodeur ait su.
  //
  // « QUI NE REND JAMAIS EAGAIN » EST UN memfd, PAS UN SOCKETPAIR, et c'est
  // la seule forme DÉTERMINISTE de ce pair : sur un socket, un lecteur non
  // bloquant plus rapide que son écrivain finit toujours par voir EAGAIN,
  // et le tampon d'un socketpair plafonne de toute façon très en dessous
  // des ~9 Mio (web::kMaxBufferBytes) qu'il faut pour faire basculer le
  // décodeur. Le moteur est d'abord un vrai socketpair -- attach() doit
  // pouvoir écrire -- puis dup2() lui substitue le memfd SOUS LE MÊME
  // NUMÉRO. La position du memfd dit alors combien la boucle a réellement
  // consommé : c'est ÇA qui discrimine.
  constexpr size_t kTaille = 16u * 1024u * 1024u;
  Fd mem(::memfd_create("faux_moteur_felon", MFD_CLOEXEC));
  REQUIRE(mem.get() >= 0);
  REQUIRE_EQ(::ftruncate(mem.get(), static_cast<off_t>(kTaille)), 0);

  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();              // la file d'envoi est vide, plus rien à écrire
  REQUIRE(host.watched_fd >= 0);
  REQUIRE_EQ(::dup2(mem.get(), host.watched_fd), host.watched_fd);

  CHECK(app.on_io(1, EPOLLIN) == IoStatus::Closed);

  const off_t lus = ::lseek(mem.get(), 0, SEEK_CUR);
  CHECK(lus > 0);
  // Le décodeur bascule dès que son tampon dépasse web::kMaxBufferBytes : la
  // boucle rend la main LÀ, au bloc près, et ne vide pas les 16 Mio.
  CHECK(static_cast<size_t>(lus) <
        web::kMaxBufferBytes + static_cast<size_t>(64 * 1024));
  CHECK(static_cast<size_t>(lus) < kTaille);

  Surface s(60, 10);
  app.render(s.root());
  CHECK(s.text_row(8).find("le moteur a envoye n'importe quoi") != std::string::npos);
}

TEST(browser_death_is_idempotent_whichever_signal_arrives_first) {
  // §7 : deux signaux, ORDRE NON GARANTI. Idempotent dans les DEUX sens :
  // un seul message, une seule bande, un seul rechargement pour un seul
  // clic -- quel que soit l'ordre d'arrivée des deux signaux de mort.
  {
    FauxMoteur m;
    WebApp app(m.launcher());
    FakeHost host;
    app.attach(host);
    app.on_resize(Size{40, 10});
    (void)m.received();

    m.nous.reset();
    REQUIRE_EQ(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
    app.on_child_exit(0);   // le second signal, après coup : ne doit rien changer

    Surface s(40, 10);
    app.render(s.root());
    CHECK(s.text_row(9).find("le moteur s'est arrete") != std::string::npos);

    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
    CHECK_EQ(count_of<web::Open>(m.received()), 1);   // un seul rechargement
  }
  {
    FauxMoteur m;
    WebApp app(m.launcher());
    FakeHost host;
    app.attach(host);
    app.on_resize(Size{40, 10});
    (void)m.received();

    app.on_child_exit(0);   // le premier signal, cette fois
    CHECK(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Ok);   // jeton déjà neutre

    Surface s(40, 10);
    app.render(s.root());
    CHECK(s.text_row(9).find("le moteur s'est arrete") != std::string::npos);

    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
    CHECK_EQ(count_of<web::Open>(m.received()), 1);
  }
}

TEST(browser_never_restarts_the_engine_by_itself) {
  // AUCUNE RELANCE AUTOMATIQUE (§7) : la bande attend un CLIC. Un compteur
  // sur le lanceur vérifie qu'aucun second moteur n'est jamais démarré tout
  // seul, même après plusieurs tours de rafraîchissement.
  int lancements = 0;
  Fd nous;
  auto lanceur = [&] {
    ++lancements;
    int sv[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) return EngineProc{};
    nous.reset(sv[0]);
    EngineProc p;
    p.pid = 0;
    p.sock.reset(sv[1]);
    return p;
  };
  WebApp app(lanceur);
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  REQUIRE_EQ(lancements, 1);

  nous.reset();   // le moteur meurt
  CHECK(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed);

  for (int i = 0; i < 5; ++i) {
    app.on_refresh();
    Surface s(40, 10);
    app.render(s.root());
  }
  CHECK_EQ(lancements, 1);   // toujours un seul : aucune relance toute seule
}

TEST(browser_reload_after_a_fruitful_session_is_never_refused) {
  // LE BUDGET NE BORNE QUE LE STÉRILE (§7, commit 6ab3a2e) : dix sessions
  // qui ont SERVI -- une grille peinte chacune -- puis un rechargement,
  // doivent toutes réussir, alors même que le budget par défaut (2)
  // refuserait deux échecs STÉRILES consécutifs.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  for (int i = 0; i < 10; ++i) {
    const uint64_t jeton = host.next_token - 1;
    m.send(web::FromEngine{grid_saying(40, 8, 0, "vivant")});
    REQUIRE_EQ(app.on_io(jeton, EPOLLIN) == IoStatus::Ok, true);
    Surface s(40, 10);
    app.render(s.root());   // served_ = true : ce moteur a peint

    m.nous.reset();   // puis il meurt
    REQUIRE_EQ(app.on_io(jeton, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);

    app.render(s.root());   // pose la géométrie de la bande
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});

    CHECK_EQ(count_of<web::Open>(m.received()), 1);   // toujours accordé
  }
}

// TROUVÉ PAR MOI, PAS DANS LE PLAN : la table de la tâche 5 ne demande que
// la moitié « jamais refusée quand fructueuse » du budget. Sans ce cas, la
// moitié « borne le stérile » d'EngineRestartBudget serait un morceau juste,
// branché sur rien -- exactement le défaut signature de ce projet (§9 bis).
TEST(browser_reload_is_eventually_refused_after_repeated_sterile_deaths) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  // Première mort STÉRILE (jamais une grille peinte) : la relance passe --
  // c'est le cas pathologique que le budget par défaut (max_sterile=2)
  // accorde encore une fois.
  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  REQUIRE_EQ(count_of<web::Open>(m.received()), 1);

  // Seconde mort STÉRILE D'AFFILÉE (le moteur relancé n'a lui non plus rien
  // peint) : la relance suivante est refusée.
  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  CHECK_EQ(count_of<web::Open>(m.received()), 0);

  // LE MESSAGE CHANGE : celui-ci dit POURQUOI ça ne redémarre plus, pas
  // pourquoi le moteur est mort -- les confondre laisserait croire qu'un
  // clic de plus pourrait encore aboutir.
  Surface s(40, 10);
  app.render(s.root());
  CHECK(s.text_row(8).find("trop d'echecs") != std::string::npos);
}

// TROUVÉ PAR MOI, PAS DANS LE PLAN NON PLUS : un moteur qui a servi UNE FOIS
// ne doit pas dispenser TOUS ceux qui le suivent de la règle du stérile --
// sans la remise à zéro de served_ à chaque start_engine(), un moteur qui a
// peint une seule grille, il y a longtemps, laisserait croire que chaque
// moteur suivant a servi aussi, et le budget ne bornerait plus jamais rien.
TEST(browser_a_fruitful_engine_does_not_shield_a_later_sterile_one) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  // Moteur 1 : SERT, puis meurt. Fructueux -> accordé, compte repart à zéro.
  m.send(web::FromEngine{grid_saying(40, 8, 0, "vivant")});
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN) == IoStatus::Ok, true);
  {
    Surface s(40, 10);
    app.render(s.root());
  }
  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  REQUIRE_EQ(count_of<web::Open>(m.received()), 1);

  // Moteur 2 (le rechargement précédent) : NE PEINT RIEN, meurt. Première
  // mort STÉRILE d'affilée -- encore accordée par le budget par défaut.
  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  REQUIRE_EQ(count_of<web::Open>(m.received()), 1);

  // Moteur 3 : NE PEINT RIEN NON PLUS, meurt. Seconde mort STÉRILE
  // d'affilée -- refusée. SANS LA REMISE À ZÉRO DE served_ dans
  // start_engine(), le moteur 1 (qui, lui, avait servi) laisserait croire à
  // tort que celui-ci a servi aussi, et cette relance serait accordée.
  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  CHECK_EQ(count_of<web::Open>(m.received()), 0);
}

// TROUVÉ PAR MOI, PAS DANS LE PLAN : reload_engine() doit repartir d'un état
// propre, sans quoi le moteur MORT contamine celui qui vient de naître.
// Deux cas, chacun un débris différent.

TEST(browser_reload_does_not_let_a_dead_engines_partial_frame_corrupt_the_next_one) {
  // dec_ peut porter un DÉBUT de trame binaire tant qu'un message n'est pas
  // complet. Sans le réinitialiser dans reload_engine(), les octets
  // orphelins d'un moteur mort en plein message se recombineraient avec les
  // premiers octets du moteur suivant.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  const std::string trame = web::encode(web::FromEngine{grid_saying(40, 8, 0, "premier")});
  REQUIRE(trame.size() > 4);
  const std::string tronquee = trame.substr(0, 4);   // jamais un message complet
  REQUIRE_EQ(::write(m.nous.get(), tronquee.data(), tronquee.size()),
             static_cast<ssize_t>(tronquee.size()));
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN) == IoStatus::Ok, true);

  m.nous.reset();   // le moteur meurt EN PLEIN MESSAGE
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);

  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  REQUIRE_EQ(count_of<web::Open>(m.received()), 1);   // le rechargement est parti

  // Le moteur NEUF envoie une grille COMPLÈTE : sans la réinitialisation de
  // dec_, les octets orphelins du moteur mort se combineraient avec ceux-ci
  // et le message serait mal décodé, voire jamais décodé.
  m.send(web::FromEngine{grid_saying(40, 8, 0, "second")});
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN) == IoStatus::Ok, true);

  Surface s2(40, 10);
  app.render(s2.root());
  bool trouve = false;
  for (int y = 0; y < 10; ++y) {
    if (s2.text_row(y).find("second") != std::string::npos) trouve = true;
  }
  CHECK(trouve);
}

// TROUVÉ PAR LA CAMPAGNE DE MUTATION, PAS DANS LE PLAN : aucun des cas
// ci-dessus ne vérifie qu'un Viewport parte APRÈS un rechargement.
// Contrairement à attach(), aucun on_resize() ne suit un rechargement -- la
// fenêtre ne change pas de taille, elle relance juste son moteur -- donc
// c'est reload_engine() lui-même qui doit l'annoncer. Sans ce message, le
// moteur neuf reste à {0,0} et ne compose jamais rien.
TEST(browser_reload_announces_the_current_viewport_to_the_new_engine) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  Surface s(40, 10);
  app.render(s.root());
  const Rect r = app.band_for_tests().button_rect_for_tests(0);
  REQUIRE(r.w > 0);
  app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});

  const auto vus = m.received();
  REQUIRE_EQ(count_of<web::Viewport>(vus), 1);
  for (const auto& msg : vus) {
    if (const auto* v = std::get_if<web::Viewport>(&msg)) {
      CHECK_EQ(v->cols, 40u);
      CHECK_EQ(v->rows, 8u);   // error_ vient d'être effacée : bas=1, pas 2
    }
  }
}

TEST(browser_reload_after_an_overflow_does_not_replay_the_old_backlog) {
  // out_ peut porter tout un passé de gestes jamais transmis -- précisément
  // la cause de la mort par débordement. Sans le vider dans
  // reload_engine(), le moteur NEUF recevrait tout ce vieux passé d'un
  // coup, avant même son premier message utile.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  (void)m.received();

  KeyEvent k;
  k.key = Key::Char;
  k.ch = U'x';
  for (int i = 0; i < 40000; ++i) app.on_key(k);   // fait déborder out_

  {
    Surface s(80, 24);
    app.render(s.root());
    CHECK(s.text_row(23).find("le moteur ne lit plus") != std::string::npos);
  }

  const Rect r = app.band_for_tests().button_rect_for_tests(0);
  REQUIRE(r.w > 0);
  app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});

  const auto vus = m.received();
  CHECK_EQ(count_of<web::Open>(vus), 1);
  CHECK_EQ(count_of<web::KeyIn>(vus), 0);   // aucun des 40000 gestes du passé
}

TEST(browser_unwatch_is_idempotent_when_child_exit_arrives_before_hangup) {
  // MEME IDEMPOTENCE, AUTRE SENS : l'enfant est recolte avant que l'EOF
  // n'atteigne le descripteur. Une fois drop_source() passe par
  // on_child_exit(), le jeton devient neutre (0) : l'appel a on_io() qui
  // suit, avec l'ANCIEN numero, ne correspond plus a rien et rend
  // IoStatus::Ok -- la meme garde `token != token_` qui protege deja toute
  // source retiree, appliquee ici un cran plus tot.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  app.on_child_exit(0);
  CHECK(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Ok);

  CHECK_EQ(host.unwatched.size(), static_cast<size_t>(1));
  Surface s(40, 10);
  app.render(s.root());
  CHECK(s.text_row(9).find("le moteur s'est arrete") != std::string::npos);
}

// -------------------------------------------------- la barre d'URL (tache 10)

TEST(browser_ctrl_l_opens_the_address_edit_without_reaching_the_engine) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  app.on_key(KeyEvent{Key::Char, U'l', mod::Ctrl});

  CHECK(app.urlbar_for_tests().editing());
  CHECK_EQ(count_of<web::KeyIn>(m.received()), 0);
}

TEST(browser_typing_and_enter_in_the_address_bar_navigates_to_what_was_typed) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  app.on_key(KeyEvent{Key::Char, U'l', mod::Ctrl});
  for (char32_t c : std::u32string(U"file:///a")) {
    app.on_key(KeyEvent{Key::Char, c, 0});
  }
  app.on_key(KeyEvent{Key::Enter, 0, 0});

  CHECK(!app.urlbar_for_tests().editing());
  const auto vus = m.received();
  CHECK_EQ(count_of<web::KeyIn>(vus), 0);   // rien de tout cela n'a fui vers le moteur
  REQUIRE_EQ(count_of<web::Navigate>(vus), 1);
  for (const auto& msg : vus) {
    if (const auto* n = std::get_if<web::Navigate>(&msg)) {
      CHECK_EQ(n->url, std::string("file:///a"));
    }
  }
}

// L'APP NE PEUT PAS EMETTRE UNE URL QUE LE FIL REFUSE.
//
// ATTENTION, ET C'EST UNE CONTESTATION DU CONSTAT DE LA REVUE : le rapport de
// tranche annonce qu'« une URL de plus de 64 Kio TAPEE dans la barre tue le
// moteur ». La mesure qui l'appuie construit le Navigate a la main et le
// donne au decodeur -- elle ne passe pas par la barre. La barre, elle, borne
// son tampon d'edition (urlbar.cpp, kMaxEditBytes = 2048), donc la saisie ne
// peut PAS atteindre kMaxUrlBytes = 65 536. Le chemin n'est pas atteignable.
//
// Ce cas epingle la propriete qui compte -- la COMPOSITION des deux bornes --
// plutot que la garde. Il passe par le VRAI appelant (Ctrl+L, frappe, Entree)
// et il rougirait le jour ou quelqu'un remonterait kMaxEditBytes au-dessus de
// kMaxUrlBytes, c'est-a-dire le jour ou le defaut deviendrait reel.
//
// La garde de navigate_to() reste ecrite, en defense de profondeur, et elle
// est DECLAREE NON DISCRIMINEE : aucun appelant de production ne peut la
// franchir aujourd'hui. Voir le commentaire sur place (browser.cpp).
TEST(browser_the_address_bar_can_never_emit_a_url_the_wire_refuses) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  app.on_key(KeyEvent{Key::Char, U'l', mod::Ctrl});
  for (int i = 0; i < 3000; ++i) app.on_key(KeyEvent{Key::Char, U'a', 0});
  app.on_key(KeyEvent{Key::Enter, 0, 0});

  const auto vus = m.received();
  REQUIRE_EQ(count_of<web::Navigate>(vus), 1);
  for (const auto& msg : vus) {
    if (const auto* n = std::get_if<web::Navigate>(&msg)) {
      CHECK(n->url.size() <= web::kMaxUrlBytes);
      // ET LA BORNE DE LA BARRE A BIEN MORDU : 3 000 frappes, 2 048 octets.
      CHECK(n->url.size() < size_t(3000));
    }
  }
}

TEST(browser_escape_cancels_the_address_edit_without_navigating) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  app.on_key(KeyEvent{Key::Char, U'l', mod::Ctrl});
  app.on_key(KeyEvent{Key::Char, U'x', 0});
  app.on_key(KeyEvent{Key::Escape, 0, 0});

  CHECK(!app.urlbar_for_tests().editing());
  CHECK_EQ(count_of<web::Navigate>(m.received()), 0);
}

TEST(browser_f5_reloads_the_current_page_without_restarting_the_engine) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  app.on_key(KeyEvent{Key::F5, 0, 0});

  const auto vus = m.received();
  CHECK_EQ(count_of<web::Open>(vus), 0);   // un vrai rechargement, pas un redemarrage
  REQUIRE_EQ(count_of<web::Navigate>(vus), 1);
  CHECK(app.loading_for_tests());
}

TEST(browser_escape_stops_the_engine_only_while_loading) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  REQUIRE(app.loading_for_tests());   // attach() vient d'envoyer un Navigate
  (void)m.received();

  app.on_key(KeyEvent{Key::Escape, 0, 0});
  CHECK_EQ(count_of<web::Stop>(m.received()), 1);

  // UNE FOIS LA GRILLE ARRIVEE, loading_ retombe : Echap redevient une
  // touche ordinaire, transmise a la page comme n'importe quelle autre.
  m.send(web::FromEngine{grid_saying(40, 8, 0, "page")});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);
  REQUIRE(!app.loading_for_tests());
  (void)m.received();

  app.on_key(KeyEvent{Key::Escape, 0, 0});
  const auto vus = m.received();
  CHECK_EQ(count_of<web::Stop>(vus), 0);
  CHECK_EQ(count_of<web::KeyIn>(vus), 1);
}

TEST(browser_loading_becomes_false_once_a_grid_arrives) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  CHECK(app.loading_for_tests());

  m.send(web::FromEngine{grid_saying(40, 8, 0, "page")});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);
  CHECK(!app.loading_for_tests());
}

// browser_alt_left_and_alt_right_are_recognised_but_do_nothing_at_j1 EST
// RETIRÉ (tâche 11) : Alt+gauche/droite envoient désormais
// HistoryBack/HistoryForward -- voir browser_alt_arrows_send_the_two_
// history_messages, qui teste exactement le geste inverse. Le garder
// aurait affirmé, dans la même suite, que le même geste n'envoie rien ET
// envoie quelque chose.

TEST(browser_clicking_the_urlbar_stop_button_sends_stop_while_loading) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  REQUIRE(app.loading_for_tests());
  (void)m.received();

  Surface s(40, 10);
  app.render(s.root());
  const Rect slot = app.urlbar_for_tests().reload_stop_rect_for_tests();
  REQUIRE(slot.w > 0);

  app.on_mouse(MouseEvent{MouseAction::Press, 0, slot.x, slot.y, 0});
  CHECK_EQ(count_of<web::Stop>(m.received()), 1);
}

TEST(browser_clicking_the_urlbar_reload_button_reloads_the_page) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  // UNE GRILLE D'ABORD : loading_ doit retomber pour que l'emplacement
  // affiche [Recharger] plutot que [x] (Stop) -- voir UrlBar::hit().
  m.send(web::FromEngine{grid_saying(40, 8, 0, "page")});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);
  REQUIRE(!app.loading_for_tests());
  (void)m.received();

  Surface s(40, 10);
  app.render(s.root());
  const Rect slot = app.urlbar_for_tests().reload_stop_rect_for_tests();
  REQUIRE(slot.w > 0);

  app.on_mouse(MouseEvent{MouseAction::Press, 0, slot.x, slot.y, 0});
  const auto vus = m.received();
  CHECK_EQ(count_of<web::Open>(vus), 0);
  CHECK_EQ(count_of<web::Navigate>(vus), 1);
  CHECK(app.loading_for_tests());
}

// browser_clicking_back_or_forward_sends_nothing_to_the_engine EST RETIRÉ
// (tâche 11) : les boutons < > de la barre d'URL envoient désormais
// HistoryBack/HistoryForward -- voir browser_the_urlbar_back_and_forward_
// buttons_are_no_longer_dead, qui exerce exactement ce même clic.

TEST(browser_clicking_the_urlbar_text_opens_the_edit) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  Surface s(40, 10);
  app.render(s.root());
  const Rect text = app.urlbar_for_tests().text_rect_for_tests();
  REQUIRE(text.w > 0);

  app.on_mouse(MouseEvent{MouseAction::Press, 0, text.x, text.y, 0});
  CHECK(app.urlbar_for_tests().editing());
}

// -------------------------------------------------- le menu contextuel (tache 10)

TEST(browser_right_click_in_the_content_area_opens_the_context_menu) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  REQUIRE(!app.menu_open_for_tests());
  (void)m.received();

  const Rect c = app.content_rect_for_tests();
  app.on_mouse(MouseEvent{MouseAction::Press, 2, c.x + 2, c.y + 1, 0});

  CHECK(app.menu_open_for_tests());
  Surface s(40, 10);
  app.render(s.root());
  std::string ecran;
  for (int y = 0; y < 10; ++y) ecran += s.text_row(y) + "\n";
  CHECK(ecran.find("Reculer") != std::string::npos);
  CHECK(ecran.find("Avancer") != std::string::npos);
  CHECK(ecran.find("Recharger") != std::string::npos);
  CHECK(ecran.find("Modifier l'adresse") != std::string::npos);
  // LES RACCOURCIS SONT AFFICHES EN FACE : c'est le motif maison
  // (« souris d'abord »).
  CHECK(ecran.find("Alt+gauche") != std::string::npos);
  CHECK(ecran.find("Ctrl+L") != std::string::npos);
}

TEST(browser_context_menu_offers_to_stop_only_while_loading) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  REQUIRE(app.loading_for_tests());
  const Rect c = app.content_rect_for_tests();
  (void)m.received();

  app.on_mouse(MouseEvent{MouseAction::Press, 2, c.x + 2, c.y + 1, 0});
  Surface s1(40, 10);
  app.render(s1.root());
  std::string avec_chargement;
  for (int y = 0; y < 10; ++y) avec_chargement += s1.text_row(y) + "\n";
  CHECK(avec_chargement.find("Arreter") != std::string::npos);

  // ferme le menu, recoit une grille (loading_ retombe), rouvre le menu.
  app.on_mouse(MouseEvent{MouseAction::Press, 0, 0, 9, 0});
  REQUIRE(!app.menu_open_for_tests());
  m.send(web::FromEngine{grid_saying(40, 8, 0, "page")});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);
  REQUIRE(!app.loading_for_tests());

  app.on_mouse(MouseEvent{MouseAction::Press, 2, c.x + 2, c.y + 1, 0});
  Surface s2(40, 10);
  app.render(s2.root());
  std::string sans_chargement;
  for (int y = 0; y < 10; ++y) sans_chargement += s2.text_row(y) + "\n";
  CHECK(sans_chargement.find("Arreter") == std::string::npos);
}

TEST(browser_choosing_reload_from_the_context_menu_reloads_the_page) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  m.send(web::FromEngine{grid_saying(40, 8, 0, "page")});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);
  REQUIRE(!app.loading_for_tests());
  const Rect c = app.content_rect_for_tests();
  (void)m.received();

  app.on_mouse(MouseEvent{MouseAction::Press, 2, c.x + 2, c.y + 1, 0});
  REQUIRE(app.menu_open_for_tests());

  Surface s(40, 10);
  app.render(s.root());
  int y = -1;
  for (int i = 0; i < 10; ++i) {
    if (s.text_row(i).find("Recharger") != std::string::npos) y = i;
  }
  REQUIRE(y >= 0);
  const int x = static_cast<int>(s.text_row(y).find("Recharger"));
  app.on_mouse(MouseEvent{MouseAction::Press, 0, x, y, 0});

  CHECK(!app.menu_open_for_tests());
  const auto vus = m.received();
  CHECK_EQ(count_of<web::Open>(vus), 0);
  REQUIRE_EQ(count_of<web::Navigate>(vus), 1);
  CHECK(app.loading_for_tests());
}

TEST(browser_a_click_outside_an_open_menu_closes_it_without_acting) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  const Rect c = app.content_rect_for_tests();
  app.on_mouse(MouseEvent{MouseAction::Press, 2, c.x + 2, c.y + 1, 0});
  REQUIRE(app.menu_open_for_tests());
  (void)m.received();

  app.on_mouse(MouseEvent{MouseAction::Press, 0, 0, 9, 0});

  CHECK(!app.menu_open_for_tests());
  CHECK(m.received().empty());
}

// -------------------------------------------------- un clic resout une edition en cours (ruling T10-R1)

// LE PRECEDENT CITE DANS LE RAPPORT DE LA TACHE 10 EST APPLIQUE EN ENTIER
// ICI : Terminal::on_mouse() valide un renommage en cours des qu'un clic
// arrive, ou qu'il tombe. UrlBar reprend la meme regle, mais ANNULE plutot
// que de valider -- une adresse a moitie tapee ne doit jamais declencher
// une navigation reseau/fichier parce qu'on a clique ailleurs (voir le
// commentaire de WebApp::on_mouse()).

TEST(browser_clicking_reload_while_editing_resolves_the_edit_and_reloads_the_real_url) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  // UNE GRILLE D'ABORD : loading_ retombe, l'emplacement affiche
  // [Recharger], pas [x] (Stop).
  m.send(web::FromEngine{grid_saying(40, 8, 0, "page")});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);
  REQUIRE(!app.loading_for_tests());

  app.on_key(KeyEvent{Key::Char, U'l', mod::Ctrl});
  REQUIRE(app.urlbar_for_tests().editing());
  app.on_key(KeyEvent{Key::Char, U'n', 0});
  app.on_key(KeyEvent{Key::Char, U'/', 0});   // un tampon qui n'est PAS l'URL reelle
  (void)m.received();

  Surface s(40, 10);
  app.render(s.root());
  const Rect slot = app.urlbar_for_tests().reload_stop_rect_for_tests();
  REQUIRE(slot.w > 0);

  app.on_mouse(MouseEvent{MouseAction::Press, 0, slot.x, slot.y, 0});

  CHECK(!app.urlbar_for_tests().editing());
  const auto vus = m.received();
  REQUIRE_EQ(count_of<web::Navigate>(vus), 1);
  for (const auto& msg : vus) {
    if (const auto* n = std::get_if<web::Navigate>(&msg)) {
      // L'URL REELLE DE LA PAGE, jamais le tampon "n/" abandonne.
      CHECK_EQ(n->url, std::string("file:///etc/os-release"));
    }
  }
}

TEST(browser_clicking_stop_while_editing_resolves_the_edit_and_still_stops) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  REQUIRE(app.loading_for_tests());   // attach() vient d'envoyer un Navigate

  app.on_key(KeyEvent{Key::Char, U'l', mod::Ctrl});
  REQUIRE(app.urlbar_for_tests().editing());
  app.on_key(KeyEvent{Key::Char, U'x', 0});
  (void)m.received();

  Surface s(40, 10);
  app.render(s.root());
  const Rect slot = app.urlbar_for_tests().reload_stop_rect_for_tests();
  REQUIRE(slot.w > 0);

  app.on_mouse(MouseEvent{MouseAction::Press, 0, slot.x, slot.y, 0});

  CHECK(!app.urlbar_for_tests().editing());
  CHECK_EQ(count_of<web::Stop>(m.received()), 1);
}

TEST(browser_clicking_the_text_zone_again_while_editing_discards_the_stale_buffer) {
  // NOTE HONNETE : pour CE cas precis, cette assertion tient DEJA sur le
  // code d'avant la ruling T10-R1 -- begin_edit() ecrase inconditionnellement
  // edit_buf_ par url_, que la nouvelle garde de on_mouse() l'ait ou non
  // annulee juste avant. Ce n'est donc PAS un cas discriminant pour cette
  // entree precise (verifie : il passe aussi sans le correctif) ; il reste
  // ici parce qu'il documente un comportement reel et voulu. Le cas
  // discriminant qui prouve la meme regle -- « un clic, ou qu'il soit » --
  // est browser_clicking_a_dead_zone_of_the_urlbar_while_editing_still_
  // resolves_it juste apres, qui vise une cellule qu'AUCUN begin_edit() ne
  // touche par ailleurs.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  app.on_key(KeyEvent{Key::Char, U'l', mod::Ctrl});
  app.on_key(KeyEvent{Key::Char, U'z', 0});   // un tampon jamais soumis

  Surface s(40, 10);
  app.render(s.root());
  const Rect text = app.urlbar_for_tests().text_rect_for_tests();
  REQUIRE(text.w > 0);

  app.on_mouse(MouseEvent{MouseAction::Press, 0, text.x, text.y, 0});

  // TOUJOURS EN EDITION (le second clic sur le texte en rouvre une), mais
  // avec l'URL REELLE, jamais le "z" abandonne -- sans quoi le second
  // begin_edit() aurait simplement ecrase le tampon en silence par-dessus
  // le precedent, ce qui n'est observable que si l'un des deux est faux.
  CHECK(app.urlbar_for_tests().editing());
  CHECK_EQ(std::string(app.urlbar_for_tests().edit_buffer_for_tests()),
           std::string("file:///etc/os-release"));
}

// LE CAS QUI DISCRIMINE VRAIMENT POUR LA ZONE DE TEXTE : une cellule de la
// rangee de la barre qui n'appartient a AUCUN bouton ni au texte (le
// blanc cosmetique entre deux boutons, voir urlbar.cpp: layout()) --
// hit() y rend Hit::None, donc RIEN dans l'ancien switch ne rappelait
// begin_edit(). Sans la garde du haut de on_mouse(), un clic ici pendant
// une edition ne faisait litteralement rien : l'edition restait ouverte
// pour toujours, exactement le defaut que Terminal::on_mouse() a ete
// ecrit pour eviter (« un clic, OU QU'IL SOIT »).
TEST(browser_clicking_a_dead_zone_of_the_urlbar_while_editing_still_resolves_it) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  app.on_key(KeyEvent{Key::Char, U'l', mod::Ctrl});
  app.on_key(KeyEvent{Key::Char, U'z', 0});
  REQUIRE(app.urlbar_for_tests().editing());

  Surface s(40, 10);
  app.render(s.root());
  const Rect back = app.urlbar_for_tests().back_rect_for_tests();
  const Rect forward = app.urlbar_for_tests().forward_rect_for_tests();
  REQUIRE(back.w > 0);
  REQUIRE(forward.w > 0);
  const int gap_x = back.x + back.w;   // la colonne juste apres `<`, avant `>`
  REQUIRE(gap_x < forward.x);
  REQUIRE(app.urlbar_for_tests().hit(gap_x, back.y) == UrlBar::Hit::None);

  app.on_mouse(MouseEvent{MouseAction::Press, 0, gap_x, back.y, 0});

  CHECK(!app.urlbar_for_tests().editing());
}

TEST(browser_clicking_the_content_area_while_editing_resolves_the_edit_and_reaches_the_page) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  m.send(web::FromEngine{grid_saying(40, 8, 0, "page")});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);
  (void)m.received();

  app.on_key(KeyEvent{Key::Char, U'l', mod::Ctrl});
  app.on_key(KeyEvent{Key::Char, U'q', 0});
  REQUIRE(app.urlbar_for_tests().editing());
  (void)m.received();

  const Rect c = app.content_rect_for_tests();
  app.on_mouse(MouseEvent{MouseAction::Press, 0, c.x + 2, c.y + 1, 0});

  CHECK(!app.urlbar_for_tests().editing());
  const auto vus = m.received();
  CHECK_EQ(count_of<web::Navigate>(vus), 0);   // le "q" abandonne n'a jamais navigue
  CHECK_EQ(count_of<web::MouseIn>(vus), 1);    // et le clic atteint bien la page
}

TEST(browser_right_click_while_editing_resolves_the_edit_before_opening_the_menu) {
  // UN CINQUIEME CAS, NON NOMME PAR LE BRIEF NI PAR LA REVUE, MAIS RESOLU
  // GRATUITEMENT PAR LA MEME REGLE (voir le commentaire de on_mouse()) :
  // sans elle, un clic droit dans le contenu pendant une edition ouvrait
  // le menu contextuel PAR-DESSUS une barre d'URL restee ouverte.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  app.on_key(KeyEvent{Key::Char, U'l', mod::Ctrl});
  REQUIRE(app.urlbar_for_tests().editing());

  const Rect c = app.content_rect_for_tests();
  app.on_mouse(MouseEvent{MouseAction::Press, 2, c.x + 2, c.y + 1, 0});

  CHECK(!app.urlbar_for_tests().editing());
  CHECK(app.menu_open_for_tests());
}

// -------------------------------------------------- le moteur bloque (tache 11)

// LE MOTEUR A LE DROIT DE BLOQUER (decision 3.3) : c'est ce qui rend le DNS
// possible, et « pas de trame depuis 10 s » n'est donc JAMAIS, a lui seul,
// une anomalie. Ce qui l'est : ne plus repondre aux GESTES -- d'ou in_seq_
// croissant et son echo dans Status. Les cinq cas ci-dessous, dans l'ordre
// du brief.

TEST(browser_stays_silent_while_the_engine_merely_works) {
  // Dix secondes SANS TRAME mais AVEC l'echo d'in_seq : aucune bande. C'est
  // le cas qui empeche la bande d'etre du harcelement.
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);   // in_seq_ = 1

  m.send(web::FromEngine{status_echoing(1)});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);   // rattrape aussitot

  horloge.advance(std::chrono::seconds(10));   // dix secondes de silence radio

  Surface s(40, 10);
  app.render(s.root());
  CHECK(s.text_row(8).find("Attendre") == std::string::npos);
  CHECK(s.text_row(8).find("Arreter") == std::string::npos);
}

TEST(browser_shows_the_waiting_band_when_gestures_stop_being_echoed) {
  // L'INVERSE : trames ou pas, un in_seq qui n'est plus renvoye declenche
  // la bande. Des trames continuent d'arriver ici expres : elles ne
  // doivent ni masquer ni retarder la bande -- seul l'echo de geste compte.
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);   // in_seq_ = 1, jamais echoe

  m.send(web::FromEngine{grid_saying(40, 8, 0, "toujours vivant")});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);

  horloge.advance(std::chrono::seconds(10));

  Surface s(40, 10);
  app.render(s.root());
  CHECK(s.text_row(8).find("Attendre") != std::string::npos);
  CHECK(s.text_row(8).find("Arreter") != std::string::npos);
}

TEST(browser_a_restarted_engine_is_never_suspected_of_the_dead_ones_unanswered_gesture) {
  // LE DÉFAUT (revue finale du jalon 1, I2 de la tranche 3) : start_engine()
  // remettait à zéro tout ce qui décrit le moteur PRÉCÉDENT -- served_,
  // last_progress_ -- mais PAS in_seq_ ni echoed_in_seq_. Le moteur neuf
  // repart pourtant d'un TabState vierge dont in_seq vaut 0, donc
  // `in_seq_ != echoed_in_seq_` restait vrai EN PERMANENCE, et dix secondes
  // plus tard la bande d'attente s'allumait sur un moteur parfaitement sain
  // -- en proposant [ Arreter ], c'est-à-dire un bouton qui tue un moteur
  // qui va bien.
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);   // in_seq_ = 1 pour le PREMIER moteur, jamais echoe

  // LE PREMIER MOTEUR MEURT, ET L'UTILISATEUR CLIQUE [Recharger].
  m.nous.reset();
  REQUIRE(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed);
  Surface s(40, 10);
  app.render(s.root());
  const Rect r = app.band_for_tests().button_rect_for_tests(0);
  REQUIRE(r.w > 0);
  app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  (void)m.received();

  // LE MOTEUR NEUF FAIT SON TRAVAIL : il peint, et il échoe l'in_seq qu'il
  // connaît -- zéro, puisqu'aucun geste ne lui a encore été envoyé.
  m.send(web::FromEngine{grid_saying(40, 8, 0, "moteur neuf, page peinte")});
  m.send(web::FromEngine{status_echoing(0)});
  REQUIRE(app.on_io(2, EPOLLIN) == IoStatus::Ok);

  // DOUZE SECONDES SANS LE MOINDRE GESTE : rien ne doit s'allumer.
  horloge.advance(std::chrono::seconds(12));
  app.render(s.root());
  CHECK(s.text_row(8).find("ne repond plus") == std::string::npos);
  CHECK(s.text_row(8).find("Arreter") == std::string::npos);
  bool page_visible = false;
  for (int y = 0; y < 10; ++y) {
    if (s.text_row(y).find("moteur neuf") != std::string::npos) page_visible = true;
  }
  CHECK(page_visible);   // le moteur neuf peint bel et bien : il va TRES bien
}

TEST(browser_reserves_an_extra_row_for_the_wait_band_when_the_engine_seems_blocked) {
  // MEME GEOMETRIE QUE LA BANDE MORTE (tache 5) : la zone de contenu perd
  // une rangee des que la bande d'attente apparait, jamais deux.
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  const Rect avant = app.content_rect_for_tests();
  CHECK_EQ(avant.h, 8);   // bas=1 tant que rien n'est signale

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);
  horloge.advance(std::chrono::seconds(10));

  const Rect apres = app.content_rect_for_tests();
  CHECK_EQ(apres.h, 7);   // bas=2 : une rangee de plus pour la bande
}

TEST(browser_never_kills_a_blocked_engine_by_itself) {
  // LE BOUTON [Arreter] EST LE SEUL CHEMIN (§7) : dix tours de
  // rafraichissement une fois le seuil largement depasse ne doivent ni
  // tuer le moteur, ni le declarer mort tout seul, ni cesser de lui parler.
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);
  (void)m.received();   // draine le premier geste : seul le second compte plus bas
  horloge.advance(std::chrono::seconds(30));   // largement au-dela du seuil

  for (int i = 0; i < 5; ++i) {
    app.on_refresh();
    Surface s(40, 10);
    app.render(s.root());
  }

  Surface s(40, 10);
  app.render(s.root());
  CHECK(s.text_row(8).find("Attendre") != std::string::npos);
  CHECK(s.text_row(8).find("Recharger") == std::string::npos);   // jamais bascule seule vers "mort"
  CHECK(host.unwatched.empty());   // drop_source() jamais appele tout seul

  KeyEvent k2{Key::Char, U'y', 0};
  app.on_key(k2);
  CHECK_EQ(count_of<web::KeyIn>(m.received()), 1);   // le moteur recoit toujours : jamais tue tout seul
}

TEST(browser_clicking_attendre_does_nothing) {
  // [Attendre] EST LE BOUTON QUI N'AGIT PAS : il n'existe que pour offrir
  // un choix explicite plutot que de laisser la bande muette.
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);
  horloge.advance(std::chrono::seconds(10));

  Surface s(40, 10);
  app.render(s.root());
  // CHERCHE LE BOUTON PAR SON TEXTE, jamais par un index suppose (M13 de la
  // campagne de mutation de cette tache : un index qui reste correct mais
  // dont le LIBELLE aurait ete permute avec [Arreter] ne se remarque pas
  // autrement).
  const int x = text_x(s, 8, "Attendre");
  REQUIRE(x >= 0);

  app.on_mouse(MouseEvent{MouseAction::Press, 0, x, 8, 0});

  Surface s2(40, 10);
  app.render(s2.root());
  CHECK(s2.text_row(8).find("Attendre") != std::string::npos);   // la bande est toujours la
  CHECK(host.unwatched.empty());
}

TEST(browser_clicking_arreter_kills_a_blocked_engine) {
  // LE SEUL CHEMIN QUI TUE (§7). Sans processus reel derriere FauxMoteur
  // (pid=0), ce qu'on peut observer est l'enchainement SYNCHRONE de
  // stop_blocked_engine() : error_ se pose, drop_source() retire la
  // surveillance, et la bande MORTE (avec [Recharger]) remplace la bande
  // d'attente -- exactement comme apres n'importe quelle autre mort.
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);
  horloge.advance(std::chrono::seconds(10));

  Surface avant(40, 10);
  app.render(avant.root());
  // CHERCHE LE BOUTON PAR SON TEXTE (M13 de la campagne de mutation de
  // cette tache -- voir text_x() et son commentaire) : un clic qui vise le
  // MOT « Arreter » plutot qu'un index verifie aussi que c'est bien LUI qui
  // tue, pas son voisin.
  const int x = text_x(avant, 8, "Arreter");
  REQUIRE(x >= 0);

  app.on_mouse(MouseEvent{MouseAction::Press, 0, x, 8, 0});

  REQUIRE_EQ(host.unwatched.size(), static_cast<size_t>(1));   // drop_source() est passe

  Surface apres(40, 10);
  app.render(apres.root());
  CHECK(apres.text_row(9).find("arrete") != std::string::npos);
  CHECK(apres.text_row(8).find("Recharger") != std::string::npos);
  CHECK(apres.text_row(8).find("Attendre") == std::string::npos);   // plus la bande d'attente

  // ET LE RECHARGEMENT MARCHE ENCORE : la mort par [Arreter] suit le meme
  // chemin que toute autre mort, jusqu'au bout.
  const Rect recharger = app.band_for_tests().button_rect_for_tests(0);
  REQUIRE(recharger.w > 0);
  app.on_mouse(MouseEvent{MouseAction::Press, 0, recharger.x, recharger.y, 0});
  CHECK_EQ(count_of<web::Open>(m.received()), 1);
}

TEST(browser_waiting_band_disappears_when_the_echo_resumes) {
  // ELLE NE COLLE PAS : un moteur qui repart efface sa bande.
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);   // in_seq_ = 1
  horloge.advance(std::chrono::seconds(10));

  Surface avant(40, 10);
  app.render(avant.root());
  REQUIRE(avant.text_row(8).find("Attendre") != std::string::npos);

  m.send(web::FromEngine{status_echoing(1)});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);

  Surface apres(40, 10);
  app.render(apres.root());
  CHECK(apres.text_row(8).find("Attendre") == std::string::npos);
  CHECK(apres.text_row(8).find("Arreter") == std::string::npos);

  // ELLE NE COLLE PAS NON PLUS SANS RATTRAPAGE COMPLET : un second geste
  // part avant tout echo (in_seq_ = 2), puis un echo arrive qui ne
  // rattrape que le PREMIER (in_seq=1, deja vu) -- ce qui suffit deja a
  // prouver que le moteur tourne, et donc a effacer la bande tout de
  // suite, meme si in_seq_ != echoed_in_seq_ reste vrai.
  app.on_key(k);   // in_seq_ = 2, encore non echo
  horloge.advance(std::chrono::seconds(10));
  Surface s3(40, 10);
  app.render(s3.root());
  REQUIRE(s3.text_row(8).find("Attendre") != std::string::npos);   // de nouveau bloque

  m.send(web::FromEngine{status_echoing(1)});   // ne rattrape PAS le second geste
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);

  Surface s4(40, 10);
  app.render(s4.root());
  CHECK(s4.text_row(8).find("Attendre") == std::string::npos);   // efface quand meme
}

TEST(browser_wakes_no_more_often_while_waiting_than_at_rest) {
  // LE PIEGE DE LA TACHE : coder la bande avec une minuterie neuve ferait
  // tourner le bureau ENTIER a un reveil periodique pour toujours --
  // Session::refresh_delay_ms() prend le MINIMUM sur toutes les fenetres.
  // refresh_ms() doit donc rendre EXACTEMENT CE QU'IL REND AU REPOS (-1),
  // que le moteur soit sain, en train de travailler, ou bloque depuis
  // longtemps : la bande se decide ailleurs (render()/content_rect(), sur
  // l'horloge DEJA relue par le plancher d'une seconde du demon), jamais
  // dans refresh_ms().
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  CHECK_EQ(app.refresh_ms(), -1);   // au repos, avant tout geste

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);
  CHECK_EQ(app.refresh_ms(), -1);   // un geste part, mais aucun credit n'est du

  horloge.advance(std::chrono::seconds(10));
  Surface s(40, 10);
  app.render(s.root());
  REQUIRE(s.text_row(8).find("Attendre") != std::string::npos);   // la bande est bien la

  CHECK_EQ(app.refresh_ms(), -1);   // MEME CADENCE QU'AU REPOS

  horloge.advance(std::chrono::hours(1));   // une heure de plus : rien ne change
  Surface s2(40, 10);
  app.render(s2.root());
  CHECK_EQ(app.refresh_ms(), -1);
}

// TROUVE PAR MOI, PAS DANS LES CINQ CAS DU BRIEF : la bande MORTE doit
// gagner sur la bande d'ATTENTE si jamais les deux conditions se
// trouvaient vraies en meme temps -- error_ prend toujours le pas, et
// content_rect()/draw_chrome()/on_mouse() court-circuitent tous les trois
// avant meme d'appeler engine_seems_blocked() des que error_ n'est pas
// vide.
TEST(browser_a_dead_engine_never_shows_the_waiting_band_even_with_an_old_unanswered_gesture) {
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);
  horloge.advance(std::chrono::seconds(10));   // le geste serait bien bloque...

  m.nous.reset();   // ...mais le moteur meurt POUR DE VRAI avant tout render()
  REQUIRE_EQ(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);

  Surface s(40, 10);
  app.render(s.root());
  CHECK(s.text_row(9).find("arrete") != std::string::npos);
  CHECK(s.text_row(8).find("Recharger") != std::string::npos);
  CHECK(s.text_row(8).find("Attendre") == std::string::npos);
}

// LA DECISION DE served_ (heritee de la tache 5, qui l'a explicitement
// laissee en suspens -- voir le commentaire du membre dans browser.hpp) :
// un geste ECHOE compte desormais pour le budget de redemarrage, pas
// seulement un Grid recu.
TEST(browser_a_gesture_echo_counts_as_service_for_the_restart_budget) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  // Moteur 1 : repond a UN geste (echo recu), ne peint JAMAIS de grille,
  // puis meurt -- sterile au sens du Grid seul, fructueux au sens du geste
  // echo.
  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);
  m.send(web::FromEngine{status_echoing(1)});
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN) == IoStatus::Ok, true);

  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  REQUIRE_EQ(count_of<web::Open>(m.received()), 1);

  // Moteur 2 : NE REPOND A RIEN, ne peint rien, meurt. Premiere mort
  // sterile d'affilee -- encore accordee par le budget par defaut (2).
  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  REQUIRE_EQ(count_of<web::Open>(m.received()), 1);

  // Moteur 3 : NE REPOND A RIEN NON PLUS, meurt. Seconde mort sterile
  // d'affilee -- refusee. SANS LE CREDIT DE L'ECHO DE GESTE au moteur 1,
  // celui-ci aurait deja compte comme sterile (aucun Grid), et cette
  // troisieme mort aurait ete la TROISIEME sterile d'affilee -- deja
  // refusee au moteur precedent. Ce test prouve donc que le moteur 1 a
  // bien remis le compteur a zero.
  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  CHECK_EQ(count_of<web::Open>(m.received()), 0);
}

TEST(browser_a_status_with_no_real_gesture_does_not_count_as_service) {
  // `!= 0` EST LA GARDE QUI COMPTE (voir le commentaire du lambda Status
  // dans browser.cpp) : un Status qui n'echo encore RIEN (in_seq=0, la
  // valeur initiale des deux cotes) ne credite PAS served_ -- distinct du
  // cas precedent (browser_a_gesture_echo_counts_as_service_for_the_
  // restart_budget), ou un VRAI geste (in_seq=1) le fait.
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  // AUCUN GESTE ENVOYE : le moteur annonce juste son etat initial, in_seq=0.
  m.send(web::FromEngine{status_echoing(0)});
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN) == IoStatus::Ok, true);

  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  REQUIRE_EQ(count_of<web::Open>(m.received()), 1);   // premiere mort sterile, encore accordee

  // Moteur 2 : meurt sterile aussi. Refuse SEULEMENT SI le moteur 1 n'a
  // PAS ete credite -- ce qui est le comportement attendu ici.
  m.nous.reset();
  REQUIRE_EQ(app.on_io(host.next_token - 1, EPOLLIN | EPOLLHUP) == IoStatus::Closed, true);
  {
    Surface s(40, 10);
    app.render(s.root());
    const Rect r = app.band_for_tests().button_rect_for_tests(0);
    REQUIRE(r.w > 0);
    app.on_mouse(MouseEvent{MouseAction::Press, 0, r.x, r.y, 0});
  }
  CHECK_EQ(count_of<web::Open>(m.received()), 0);
}

TEST(browser_a_freshly_restarted_engine_is_not_immediately_accused_of_being_blocked) {
  // SANS LA REMISE A ZERO DE last_progress_ DANS start_engine(), un moteur
  // neuf herite du compte a rebours de son predecesseur : in_seq_ ne
  // redescend jamais (ce n'est pas un identifiant de moteur), donc
  // in_seq_ != echoed_in_seq_ peut deja etre vrai des la naissance du
  // second moteur si le premier n'a jamais echo -- et sans la remise a
  // zero, la bande d'attente apparaitrait IMMEDIATEMENT apres un
  // redemarrage, sur un moteur qui n'a pourtant pas eu une seconde pour
  // repondre a quoi que ce soit.
  FakeClock horloge;
  FauxMoteur m;
  WebApp app(m.launcher(), std::ref(horloge));
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.received();

  KeyEvent k{Key::Char, U'x', 0};
  app.on_key(k);   // in_seq_ = 1, jamais echo par le moteur 1
  horloge.advance(std::chrono::seconds(10));

  Surface avant(40, 10);
  app.render(avant.root());
  REQUIRE(avant.text_row(8).find("Attendre") != std::string::npos);   // bloque, comme attendu

  const int x = text_x(avant, 8, "Arreter");   // cherche par le texte, voir text_x()
  REQUIRE(x >= 0);
  app.on_mouse(MouseEvent{MouseAction::Press, 0, x, 8, 0});   // tue le moteur 1

  // UN render() POUR POSER LA GEOMETRIE DE band_ (la bande MORTE, avec
  // [Recharger]) : elle n'existe qu'a partir du PROCHAIN draw_chrome(),
  // jamais posee par on_mouse() lui-meme.
  Surface geometrie(40, 10);
  app.render(geometrie.root());
  const Rect recharger = app.band_for_tests().button_rect_for_tests(0);
  REQUIRE(recharger.w > 0);
  app.on_mouse(MouseEvent{MouseAction::Press, 0, recharger.x, recharger.y, 0});   // moteur 2

  // AUCUN TEMPS N'A PASSE depuis le redemarrage : le moteur 2 vient de
  // naitre, et in_seq_ (toujours 1, jamais remis a zero -- ce n'est pas un
  // identifiant de moteur) reste different d'echoed_in_seq_ (toujours 0
  // aussi). Sans la remise a zero de last_progress_, la bande
  // reapparaitrait immediatement.
  Surface apres(40, 10);
  app.render(apres.root());
  CHECK(apres.text_row(8).find("Attendre") == std::string::npos);
}

TEST(browser_alt_arrows_send_the_two_history_messages) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  (void)m.received();

  KeyEvent gauche;
  gauche.key = Key::Left;
  gauche.mods = mod::Alt;
  app.on_key(gauche);
  KeyEvent droite;
  droite.key = Key::Right;
  droite.mods = mod::Alt;
  app.on_key(droite);

  const auto vus = m.received();
  CHECK_EQ(count_of<web::HistoryBack>(vus), 1);
  CHECK_EQ(count_of<web::HistoryForward>(vus), 1);
  // ET LE GESTE RESTE AVALÉ, jamais transmis comme une simple flèche : la
  // page ne doit pas voir passer un Alt+gauche.
  CHECK_EQ(count_of<web::KeyIn>(vus), 0);
}

TEST(browser_the_urlbar_back_and_forward_buttons_are_no_longer_dead) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  Surface s(80, 24);
  app.render(s.root());
  (void)m.received();

  // Les rectangles réellement peints, jamais des coordonnées devinées :
  // hit() répond d'après ce qui a été dessiné.
  for (int x = 0; x < 80; ++x) {
    if (app.urlbar_for_tests().hit(x, 0) == UrlBar::Hit::Back) {
      app.on_mouse(MouseEvent{MouseAction::Press, 0, x, 0, 0});
      break;
    }
  }
  for (int x = 0; x < 80; ++x) {
    if (app.urlbar_for_tests().hit(x, 0) == UrlBar::Hit::Forward) {
      app.on_mouse(MouseEvent{MouseAction::Press, 0, x, 0, 0});
      break;
    }
  }
  const auto vus = m.received();
  CHECK_EQ(count_of<web::HistoryBack>(vus), 1);
  CHECK_EQ(count_of<web::HistoryForward>(vus), 1);
}

// ATTENTION -- CE CAS APPELAIT LE GESTIONNAIRE LUI-MEME, ET LE §9 bis DE
// docs/REPRISE.md CONDAMNE CE MOTIF NOMMEMENT (« Un test qui appelle la
// methode elle-meme ne teste jamais son appelant »). Il faisait
// `app.run_context_menu_for_tests(Cmd::Back)`, un accesseur ajoute pour lui
// seul, avec pour justification « sans cet accesseur, l'entree Back/Forward
// du menu resterait morte ET sans cas ». C'etait faux : le meme fichier,
// 800 lignes plus haut, couvre « Recharger » par son APPELANT REEL -- clic
// droit, render(), recherche de l'etiquette DANS LA SURFACE PEINTE, clic sur
// la ligne. Le meme motif couvre « Reculer » et « Avancer ». Et c'est le
// jalon qui cite cette phrase AILLEURS pour refuser un pont d'objet hote.
TEST(browser_choosing_back_and_forward_from_the_context_menu_reaches_the_engine) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  m.send(web::FromEngine{grid_saying(40, 8, 0, "page")});
  REQUIRE_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);
  const Rect c = app.content_rect_for_tests();

  for (const char* etiquette : {"Reculer", "Avancer"}) {
    (void)m.received();
    app.on_mouse(MouseEvent{MouseAction::Press, 2, c.x + 2, c.y + 1, 0});
    REQUIRE(app.menu_open_for_tests());
    Surface s(40, 10);
    app.render(s.root());
    int y = -1;
    for (int i = 0; i < 10; ++i) {
      if (s.text_row(i).find(etiquette) != std::string::npos) y = i;
    }
    REQUIRE(y >= 0);
    const int x = static_cast<int>(s.text_row(y).find(etiquette));
    app.on_mouse(MouseEvent{MouseAction::Press, 0, x, y, 0});
    CHECK(!app.menu_open_for_tests());
    const auto vus = m.received();
    if (std::string(etiquette) == "Reculer") {
      CHECK_EQ(count_of<web::HistoryBack>(vus), 1);
      CHECK_EQ(count_of<web::HistoryForward>(vus), 0);
    } else {
      CHECK_EQ(count_of<web::HistoryForward>(vus), 1);
      CHECK_EQ(count_of<web::HistoryBack>(vus), 0);
    }
  }
}

TEST(browser_shows_the_page_title_instead_of_the_constant) {
  FauxMoteur m;
  WebApp app(m.launcher());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  CHECK_EQ(host.title, std::string("Navigateur"));

  web::Status s;
  s.tab = 0;
  s.title = "Un titre de page";
  s.url = "file:///var/tmp/x.html";
  m.send(web::FromEngine{s});
  // DIVERGENCE DÉCLARÉE (rapport de tâche) : le brief écrivait
  // `app.on_readable()`, une méthode que WebApp n'a jamais eue -- l'App
  // lit ses octets par on_io(token, events), le jeton 1 étant celui que
  // FakeHost::watch() rend au premier watch() de attach() (voir
  // browser_paints_the_grid_it_received et les dizaines de cas voisins).
  (void)app.on_io(1, EPOLLIN);

  CHECK_EQ(host.title, std::string("Un titre de page"));
  Surface surf(80, 24);
  app.render(surf.root());
  bool vu = false;
  for (int y = 0; y < 24; ++y) {
    if (surf.text_row(y).find("Un titre de page") != std::string::npos) vu = true;
  }
  CHECK(vu);
}
