#include "apps/browser/browser.hpp"

#include <signal.h>
#include <sys/epoll.h>
#include <unistd.h>

#include <cerrno>
#include <utility>

#include "common/overloaded.hpp"
#include "render/width.hpp"

namespace sshos {
namespace {

// L'ONGLET UNIQUE DU J1. Les onglets multiples arrivent au J7 ; le champ
// existe dès maintenant parce que le protocole le porte, et parce qu'un
// identifiant ajouté après coup se retrouve toujours à valoir zéro quelque
// part.
constexpr web::TabId kTab = 0;

// Le plafond de CE QU'ON ENVOIE au moteur. Ce sens-là ne transporte que des
// messages de contrôle, bornés par la vitesse de frappe : s'il déborde, ce
// n'est pas de la contre-pression, c'est un moteur qui ne lit plus.
constexpr size_t kEngineOutCeiling = 256u * 1024u;

// Un réveil, juste assez tôt pour émettre le crédit du tour précédent, et
// JAMAIS de réveil au repos.
constexpr int kCreditWakeMs = 1;

}  // namespace

WebApp::WebApp(std::function<EngineProc()> launcher)
    : launcher_(std::move(launcher)), out_(kEngineOutCeiling) {}

WebApp::~WebApp() {
  // Le moteur meurt avec sa fenêtre. SIGKILL AU GROUPE : setsid() a été
  // appelé dans l'enfant précisément pour que ce geste-ci atteigne tout ce
  // que le moteur a pu engendrer, et rien d'autre.
  if (engine_.pid > 0) ::kill(-engine_.pid, SIGKILL);
}

void WebApp::start_engine() {
  engine_ = launcher_();
  if (!engine_.ok()) {
    error_ = engine_.error.empty() ? "le moteur n'a pas demarre" : engine_.error;
    return;
  }
  set_nonblock(engine_.sock.get());
  token_ = host_->watch(engine_.sock.get(), EPOLLIN);
  // On ne surveille un enfant que s'il en existe un : le lanceur des tests
  // rend un socketpair sans processus derrière.
  if (engine_.pid > 0) host_->watch_child(engine_.pid);
}

void WebApp::attach(Host& host) {
  host_ = &host;
  host_->set_title("Navigateur");
  start_engine();
  if (error_.empty()) {
    send(web::ToEngine{web::Open{kTab}});
    send(web::ToEngine{web::Navigate{kTab, url_}});
  }
  // AUCUN Viewport ICI, et c'est vérifié dans le code du démon, pas supposé :
  // Session::render() appelle on_resize() juste avant le premier render() de
  // toute fenêtre neuve, parce que `sent_size` naît à {0,0} et ne peut donc
  // pas égaler la taille cliente réelle (session.cpp, la boucle de
  // composition). Le viewport part donc de là, avec la VRAIE taille.
  //
  // En annoncer un ici obligerait à inventer une taille -- 80x24 par défaut --
  // que le moteur mettrait en page pour rien avant d'être corrigé une trame
  // plus tard. Une taille inventée sur le fil est un mensonge, même
  // supersédé.
}

void WebApp::send(const web::ToEngine& m) {
  // UN MOTEUR DEJA DECLARE MORT (error_ non vide) N'EST PLUS UN
  // DESTINATAIRE : sans cette garde, un geste tardif (une frappe apres que
  // le moteur a raccroche) rappellerait pump_out(), qui rappellerait
  // rearm() -- et ENREGISTRERAIT DE NOUVEAU un jeton que drop_source()
  // vient de retirer.
  if (!error_.empty() || !engine_.sock.valid()) return;
  out_.push(web::encode(m));
  pump_out();
}

void WebApp::pump_out() {
  if (!error_.empty() || !engine_.sock.valid()) return;
  // UN DÉBORDEMENT ICI N'EST PAS DE LA CONTRE-PRESSION. Ce sens ne porte que
  // du contrôle : s'il s'accumule, c'est que le moteur ne lit plus. On le
  // traite comme une mort, ce qu'il est fonctionnellement -- et depuis la
  // ronde de correction 2, ce chemin le fait vraiment : drop_source()
  // retire le jeton comme les trois autres chemins de mort, plutôt que de
  // le laisser enregistré dans un epoll DE NIVEAU face à un moteur qui n'a
  // jamais raccroché.
  if (out_.take_overflow() != OutQueue::Overflow::None) {
    error_ = "le moteur ne lit plus";
    drop_source();
    return;
  }
  out_.flush(engine_.sock.get());
  rearm(out_.wants_write());
}

void WebApp::rearm(bool want_write) {
  // JAMAIS D'EPOLLOUT PERMANENT. Il est de niveau, donc toujours prêt : le
  // laisser armé ferait tourner le démon à vide, ce que le critère 6 du
  // §14.5 mesure à la sonde. On ne l'arme que tant qu'il reste à écrire.
  if (want_write == watching_write_) return;
  if (token_ != 0) host_->unwatch(token_);
  token_ = host_->watch(engine_.sock.get(),
                        want_write ? (EPOLLIN | EPOLLOUT) : EPOLLIN);
  watching_write_ = want_write;
}

void WebApp::drop_source() {
  // IDEMPOTENTE PAR CONSTRUCTION : host_->unwatch() tolere deja un jeton
  // inconnu (son propre commentaire anticipe une application qui se
  // debranche deux fois), et cette garde evite meme de le lui redemander.
  // token_ = 0 EST LA PARTIE QUI COMPTE : c'est elle qui rend un second
  // appel a on_io() avec l'ancien numero inoffensif (`token != token_`),
  // et qui empeche rearm() de reenregistrer quoi que ce soit pour un
  // moteur deja mort (voir la garde sur error_ dans send()/pump_out()).
  if (token_ == 0 || host_ == nullptr) return;
  host_->unwatch(token_);
  token_ = 0;
  watching_write_ = false;
}

Rect WebApp::content_rect(Size s) const {
  // Rangée 0 : la barre d'URL. Dernière rangée : la ligne d'état. Une rangée
  // de plus pour la bande quand le moteur est mort (tâche 5).
  const int haut = 1;
  const int bas = error_.empty() ? 1 : 2;
  const int h = s.h - haut - bas;
  return Rect{0, haut, s.w > 0 ? s.w : 0, h > 0 ? h : 0};
}

void WebApp::on_resize(Size s) {
  size_ = s;
  const Rect c = content_rect(s);
  send(web::ToEngine{web::Viewport{kTab, static_cast<uint16_t>(c.w),
                                   static_cast<uint16_t>(c.h)}});
}

void WebApp::on_key(const KeyEvent& k) {
  ++in_seq_;
  send(web::ToEngine{web::KeyIn{kTab, in_seq_, static_cast<uint16_t>(k.key),
                                k.ch, k.mods}});
}

void WebApp::on_mouse(const MouseEvent& m) {
  const Rect c = content_rect(size_);
  if (!c.contains(m.x, m.y)) return;   // le chrome sera servi à la tâche 10
  ++in_seq_;
  send(web::ToEngine{web::MouseIn{kTab, in_seq_, static_cast<uint8_t>(m.action),
                                  m.button, static_cast<uint16_t>(m.x),
                                  static_cast<uint16_t>(m.y - c.y), m.mods}});
}

IoStatus WebApp::on_io(uint64_t token, uint32_t events) {
  if (token != token_) return IoStatus::Ok;

  if ((events & EPOLLOUT) != 0) pump_out();

  if ((events & EPOLLIN) != 0) {
    char buf[64 * 1024];
    for (;;) {
      const ssize_t n = ::read(engine_.sock.get(), buf, sizeof buf);
      if (n > 0) {
        dec_.feed(std::string_view(buf, static_cast<size_t>(n)));
        continue;
      }
      if (n == 0) { events |= EPOLLHUP; break; }
      if (errno == EINTR) continue;
      break;   // EAGAIN : plus rien à lire pour ce tour
    }

    while (const auto msg = dec_.next()) {
      std::visit(overloaded{
                     [&](const web::Grid& g) {
                       grid_ = g;
                       have_grid_ = true;
                       // PAS DE ack_due_ ICI : le crédit se pose à la
                       // PEINTURE (render()), jamais à la réception -- voir
                       // le commentaire du membre dans browser.hpp. Une
                       // grille reçue ici peut être remplacée par une
                       // suivante avant tout render(), ou n'être jamais
                       // peinte du tout (fenêtre minimisée ou recouverte) :
                       // aucun de ces cas ne doit rendre un crédit pour une
                       // trame que l'utilisateur n'a jamais vue.
                     },
                     [&](const web::Status& s) {
                       title_ = s.title;
                       url_ = s.url;
                       echoed_in_seq_ = s.in_seq;
                     },
                 },
                 *msg);
      host_->invalidate();
    }

    if (dec_.failed()) {
      // MOTEUR FÉLON. Un tag inconnu compris : ce processus n'est pas celui
      // qu'on a lancé, ou il a été détourné. SIGKILL au groupe, pas de
      // question.
      if (engine_.pid > 0) ::kill(-engine_.pid, SIGKILL);
      error_ = "le moteur a envoye n'importe quoi";
      drop_source();
      host_->invalidate();
      return IoStatus::Closed;
    }
  }

  if ((events & (EPOLLHUP | EPOLLERR)) != 0) {
    // PAS DE GARDE `if (error_.empty())` ICI, ET C'EST PROUVÉ, PAS SUPPOSÉ
    // (ronde de correction 2) : les CINQ sites qui écrivent error_ dans ce
    // fichier laissent tous token_ à 0 avant de rendre la main -- soit il
    // n'a jamais été affecté (start_engine(), avant le premier watch()),
    // soit drop_source() vient de le neutraliser (ici, la branche félonne,
    // le débordement de pump_out(), on_child_exit()). Or CETTE branche
    // n'est atteinte QUE si `token == token_`, donc SEULEMENT quand token_
    // est encore non nul -- ce qui, par ce même invariant, veut dire
    // qu'AUCUN des cinq sites n'a encore tourné, donc qu'error_ est encore
    // vide à coup sûr. Une garde qui ne peut jamais voir sa condition
    // fausse ne protège plus rien : la retirer ne change aucun
    // comportement observable, et un `if` qu'aucun test ne peut plus
    // distinguer de son absence est le défaut même que ce projet traque
    // (§9 bis).
    //
    // LE CAS RESTANT, RENDU EXPLICITE : `events` peut porter EPOLLOUT ET
    // EPOLLHUP à la fois dans le même appel à on_io(), et le pump_out() de
    // la branche EPOLLOUT (plus haut dans cette fonction) tourne AVANT ce
    // test -- qui, lui, ne relit que le masque `events` reçu en paramètre,
    // jamais token_. Si ce pump_out()-là pouvait encore DÉCOUVRIR un
    // débordement, il poserait error_ et neutraliserait token_ entre les
    // deux tests, et la preuve ci-dessus -- qui ne regarde que l'état AVANT
    // l'appel -- ne le verrait pas. Elle ne le voit pas parce que ce n'est
    // structurellement pas possible : dans TOUT ce fichier, out_.push() et
    // la lecture de take_overflow() qui le suit ne sont JAMAIS séparés --
    // send() les appelle l'un après l'autre, dans le même appel, sans
    // retour intermédiaire à l'appelant (voir send() et pump_out() plus
    // haut). Un débordement est donc TOUJOURS détecté, et son error_ posé,
    // au moment même du send() qui l'a causé -- jamais plus tard, au
    // prochain EPOLLOUT. Le pump_out() de la branche EPOLLOUT ci-dessus ne
    // fait donc jamais qu'écouler un tampon déjà sous le plafond ou constater
    // un débordement DÉJÀ traité (auquel cas token_ vaut déjà 0 depuis ce
    // send() antérieur, et cet appel à on_io() n'aurait même pas passé la
    // garde `token != token_` en tête de fonction). Cette dépendance --
    // push() et take_overflow() toujours couplés dans le même appel -- est
    // ce qui ferme la preuve ; elle n'est vraie que parce que ce fichier ne
    // pousse jamais dans out_ ailleurs que dans send().
    error_ = "le moteur s'est arrete";
    drop_source();
    host_->invalidate();
    return IoStatus::Closed;
  }

  return IoStatus::Ok;
}

void WebApp::on_child_exit(int) {
  // CE CHEMIN-CI ARRIVE PAR SIGCHLD, TOTALEMENT HORS DE L'EPOLL DE CE
  // DESCRIPTEUR, donc lui aussi doit retirer la surveillance : rien
  // d'autre ne le fera si l'EOF n'arrive jamais (l'enfant peut mourir
  // sans jamais fermer proprement son bout, ou l'ordre peut s'inverser).
  //
  // LA GARDE `if (error_.empty())` RESTE ICI, ET N'EST PLUS LA MÊME
  // STRUCTURE QUE LA BRANCHE EPOLLHUP DE on_io() : celle-là a pu retirer sa
  // garde parce qu'elle n'est atteinte que par un jeton encore valide, donc
  // par un premier passage garanti (voir sa preuve, plus haut dans ce
  // fichier). Ce chemin-ci n'a pas cette garantie -- il arrive par SIGCHLD,
  // un canal totalement séparé de l'epoll, qui peut donc courir APRÈS un
  // EOF ou un tag félon déjà traités sur ce même descripteur. La garde ici
  // protège un cas réel : l'idempotence face à on_io() (voir les deux cas
  // browser_unwatch_is_idempotent_when_..._arrives_before_...), pas un
  // vestige.
  if (error_.empty()) error_ = "le moteur s'est arrete";
  drop_source();
  if (host_ != nullptr) host_->invalidate();
}

void WebApp::on_refresh() {
  if (ack_due_ == 0) return;
  // VIDÉ AVANT D'ENVOYER, JAMAIS APRÈS. `refresh_ms()` rend kCreditWakeMs
  // tant que ack_due_ est posé, et Session::refresh_delay_ms() prend le
  // MINIMUM sur toutes les fenêtres : un ack_due_ qui ne retomberait pas --
  // moteur mort, tube plein, envoi échoué -- ferait tourner le démon ENTIER
  // à un réveil par milliseconde, POUR TOUJOURS. C'est trait pour trait le
  // défaut de boucle active mesuré à 201 jiffies / 2 s au jalon 1.
  //
  // Un crédit perdu ne coûte qu'une trame ; une boucle active coûte le
  // bureau. L'ordre des deux lignes qui suivent est donc la décision, pas
  // un détail.
  //
  // ÉQUIVALENCE DÉCLARÉE ICI (campagne de mutation, M14 -- inverser cet
  // ordre, vider ack_due_ APRÈS send() plutôt qu'avant) : survit à toute la
  // suite filtrée, y compris browser_stops_asking_for_wakeups_even_when_
  // the_credit_cannot_be_sent qui vise exactement ce cas. Vérifié inobservable,
  // pas supposé : send() ne lance jamais d'exception dans ce fichier, ce
  // démon est MONO-THREAD (§4 des contraintes), et rien dans send()/
  // pump_out()/drop_source() ne rappelle refresh_ms() ou on_refresh() --
  // aucun code ne peut donc observer ack_due_ ENTRE les deux lignes qui
  // suivent : à la sortie de cette fonction, il vaut 0 dans les deux ordres.
  // L'ordre choisi reste néanmoins le bon : il protège contre un
  // rappel FUTUR qui n'existe pas encore (un send() qui deviendrait
  // réentrant), pas contre quoi que ce soit d'observable aujourd'hui.
  const uint32_t seq = ack_due_;
  ack_due_ = 0;
  send(web::ToEngine{web::Credit{kTab, seq}});
}

int WebApp::refresh_ms() const {
  // -1 AU REPOS, et c'est un critère de fin du jalon. Le seul réveil que ce
  // navigateur demande est celui qui lui sert à rendre son crédit (tâche 4) :
  // court (kCreditWakeMs), et seulement tant qu'une grille reçue attend son
  // accusé de réception.
  return ack_due_ != 0 ? kCreditWakeMs : -1;
}

void WebApp::draw_chrome(View v) {
  const Style barre{Color::def(), Color::def(), attr::Reverse};
  v.fill(Rect{0, 0, v.w(), 1}, barre);
  v.text(1, 0, url_, barre);

  const int y = v.h() - 1;
  if (y > 0) {
    const Style etat{Color::def(), Color::def(), attr::Dim};
    v.fill(Rect{0, y, v.w(), 1}, etat);
    v.text(1, y, error_.empty() ? title_ : error_, etat);
  }
}

void WebApp::render(View v) {
  draw_chrome(v);
  if (!have_grid_) return;

  const Rect c = content_rect(Size{v.w(), v.h()});
  if (c.h <= 0 || c.w <= 0) return;
  View page = v.sub(c);

  for (const web::WireRow& row : grid_.rows_data) {
    int x = 0;
    for (const web::WireRun& run : row.runs) {
      const Style st{run.fg, run.bg, run.attrs};
      for (uint16_t k = 0; k < run.count; ++k) {
        page.put(x, row.y, run.ch, st);
        x += char_width(run.ch);
      }
    }
  }

  // POSE L'ACQUITTEMENT, N'ÉCRIT RIEN. La trame que le démon compose en ce
  // moment même contient désormais cette grille ; c'est ÇA qu'on acquitte,
  // et c'est pour cela que le crédit ne peut pas partir d'ici : render() ne
  // doit toucher ni au disque ni au réseau.
  ack_due_ = grid_.seq;
}

}  // namespace sshos
