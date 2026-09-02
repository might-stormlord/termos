#include "apps/browser/browser.hpp"

#include <signal.h>
#include <sys/epoll.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <utility>

#include "common/drain.hpp"
#include "common/overloaded.hpp"
#include "render/width.hpp"
#include "web/url/url.hpp"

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

// SANS ÉCHO DE GESTE DEPUIS CE DÉLAI, LE MOTEUR "SEMBLE" BLOQUÉ (tâche 11,
// §7.3.3) : dix secondes, la valeur du brief. « Semble » compte : rien ici
// ne PROUVE que le moteur est mort ou en boucle, seulement qu'il n'a pas
// traité un geste depuis ce temps -- ce qui est son droit (décision 3.3),
// mais que le CHROME doit signaler pour offrir [Arrêter], jamais l'exécuter
// tout seul.
constexpr auto kBlockedThreshold = std::chrono::seconds(10);

}  // namespace

WebApp::WebApp(std::function<EngineProc()> launcher,
               std::function<std::chrono::steady_clock::time_point()> now)
    : launcher_(std::move(launcher)), out_(kEngineOutCeiling), now_fn_(std::move(now)) {}

WebApp::~WebApp() {
  // Le moteur meurt avec sa fenêtre. SIGKILL AU GROUPE : setsid() a été
  // appelé dans l'enfant précisément pour que ce geste-ci atteigne tout ce
  // que le moteur a pu engendrer, et rien d'autre.
  if (engine_.pid > 0) ::kill(-engine_.pid, SIGKILL);
}

void WebApp::start_engine() {
  // CE MOTEUR-CI N'A ENCORE RIEN PROUVÉ : remis à faux à CHAQUE démarrage,
  // qu'il s'agisse du tout premier (attach()) ou d'une relance
  // (reload_engine(), qui lit served_ juste AVANT cet appel pour savoir si
  // le moteur PRÉCÉDENT, lui, avait servi).
  served_ = false;
  // CE MOTEUR-CI N'A PAS ENCORE ÉTÉ SOUPÇONNÉ NON PLUS (tâche 11) : il a
  // droit à kBlockedThreshold COMPLET avant qu'engine_seems_blocked() ne
  // s'alarme, même s'il n'a encore rien dit -- sans cette remise à zéro, un
  // moteur qui redémarre après une longue attente hériterait du compte à
  // rebours de son prédécesseur et pourrait se voir accuser d'être bloqué
  // avant même d'avoir eu la chance de répondre à quoi que ce soit.
  last_progress_ = now_fn_();
  // ET CE MOTEUR-CI N'A ENCORE RIEN FAIT CRÉDITER : un moteur neuf repart
  // de `seq = 1` (compose() fait `++st.seq`), et un acked_seq_ hérité du
  // précédent pourrait coïncider avec la toute première grille du neuf --
  // qui ne serait alors jamais créditée, et le navigateur se figerait après
  // une trame. Même raison que served_ et last_progress_ juste au-dessus.
  acked_seq_ = 0;
  // ET LES DEUX COMPTEURS DE SÉQUENCE DE GESTE (revue finale du jalon 1,
  // I2 de la tranche 3). Ils ne l'étaient pas, et le moteur NEUF repart
  // pourtant d'un TabState vierge dont `in_seq` vaut 0 : dès qu'un seul
  // geste avait été envoyé au moteur précédent, on obtenait
  //   in_seq_        = 1  (hérité du moteur mort)
  //   echoed_in_seq_ = 0  (le premier Status du moteur neuf)
  //   last_progress_ = maintenant
  // c'est-à-dire `in_seq_ != echoed_in_seq_` VRAI EN PERMANENCE -- et dix
  // secondes plus tard la bande « le moteur ne repond plus aux gestes »
  // s'allumait sur un moteur qui avait chargé, mis en page et peint sa
  // page sans une erreur, en proposant [ Arreter ], c'est-à-dire un bouton
  // qui TUE UN MOTEUR SAIN. Reproduit bout en bout : appuyer sur
  // [Recharger], sortir la souris de la fenêtre, relâcher dehors -- le
  // relâchement ne retombe alors pas dans content_rect(), donc il
  // n'incrémente pas in_seq_ et ne resynchronise plus les compteurs par
  // accident.
  in_seq_ = 0;
  echoed_in_seq_ = 0;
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
    loading_ = true;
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

void WebApp::reload_engine() {
  // LE BUDGET NE BORNE QUE LE STÉRILE (§7, commit 6ab3a2e) : `served_` dit
  // si LE MOTEUR QUI VIENT DE MOURIR a peint une grille pendant sa vie ;
  // c'est cette valeur-là, capturée AVANT que start_engine() ne la remette
  // à faux pour le suivant, qui décide si CE redémarrage-ci compte comme
  // fructueux.
  const bool fruitful = served_;
  if (!restarts_.allow(fruitful)) {
    // UN MESSAGE DISTINCT : le premier disait POURQUOI le moteur est mort,
    // celui-ci dit pourquoi il ne redémarre PAS. Les confondre laisserait
    // croire qu'un clic de plus pourrait encore aboutir.
    error_ = "trop d'echecs de suite, le moteur reste arrete";
    return;
  }

  // LE MOTEUR PRÉCÉDENT NE LAISSE RIEN DERRIÈRE LUI. dec_ peut porter un
  // début de trame binaire du moteur mort : le nourrir des octets du
  // PROCHAIN moteur le ferait interpréter un message fantôme, jamais vu
  // avant (voir OutQueue::take_overflow(), qui documente exactement ce
  // danger pour le sens inverse). out_ peut de même porter tout un passé de
  // gestes jamais transmis -- typiquement la cause même de la mort par
  // débordement -- qu'un nouveau moteur, encore vierge, n'a aucune raison
  // de recevoir d'un coup à son premier octet.
  //
  // ÉQUIVALENCE DE MUTATION DÉCLARÉE ICI, POUR LA LIGNE out_ SEULE
  // (campagne de la tâche 5, M11_reload_keeps_old_outqueue) : la retirer
  // survit à la suite filtrée, y compris à
  // browser_reload_after_an_overflow_does_not_replay_the_old_backlog qui
  // vise exactement ce cas. Vérifié inobservable, pas supposé :
  // OutQueue::push() (src/common/outqueue.cpp) appelle release_buffer() --
  // qui vide buf_ et remet off_ à zéro -- au moment MÊME du rejet qui
  // dépasse le plafond, donc AVANT que pump_out() ne détecte le
  // débordement et ne pose error_. Le seul chemin de test qui produit un
  // out_ non vide au moment de la mort (le débordement) le vide donc déjà
  // lui-même, par un mécanisme entièrement différent. La ligne reste
  // néanmoins correcte et n'est PAS retirée : elle protège une course plus
  // étroite qu'aucun cas ici ne construit -- une mort par EPOLLHUP/fin
  // d'enfant survenant PENDANT qu'un flush() partiel laisse encore des
  // octets en attente (wants_write() vrai, sans jamais avoir atteint le
  // plafond) -- qui dépend d'un tampon noyau précisément rempli, donc
  // fragile à provoquer à coup sûr dans un test rapide.
  dec_ = web::FromEngineDecoder{};
  out_ = OutQueue(kEngineOutCeiling);

  error_.clear();
  start_engine();
  if (!error_.empty()) return;   // start_engine() vient de reporter un echec neuf

  send(web::ToEngine{web::Open{kTab}});
  send(web::ToEngine{web::Navigate{kTab, url_}});
  loading_ = true;
  // CONTRAIREMENT À attach() : ici aucun on_resize() ne suit automatiquement
  // (la fenêtre ne change pas de taille, elle relance juste son moteur), donc
  // c'est reload_engine() qui doit annoncer le VRAI viewport actuel -- sans
  // quoi le moteur neuf resterait à {0,0} et ne composerait jamais rien.
  const Rect c = content_rect(size_);
  send(web::ToEngine{
      web::Viewport{kTab, static_cast<uint16_t>(c.w), static_cast<uint16_t>(c.h)}});
}

void WebApp::reload_page() {
  // CONTRAIREMENT A reload_engine() CI-DESSUS : le moteur est toujours
  // vivant ici, on lui redemande juste la MEME URL. send() garde deja la
  // porte fermee si error_ n'est pas vide entre-temps.
  send(web::ToEngine{web::Navigate{kTab, url_}});
  loading_ = true;
}

void WebApp::navigate_to(std::string typed) {
  // serialize() NORMALISE CE QUE LA BARRE AFFICHE ENSUITE (tache 10, voir
  // le paragraphe orpheline-declaree retire de web/url/url.hpp) : sans
  // base ici (WebApp ne garde qu'une chaine, pas une web::Url analysee), ce
  // n'est qu'un affichage au mieux -- le moteur refait sa PROPRE analyse
  // avec la vraie URL de base de l'onglet (web/renderer/renderer.cpp) et
  // c'est SON resultat qui fait foi pour la navigation. Une saisie que
  // cette analyse locale refuse part donc quand meme, TELLE QUELLE, au
  // moteur, qui sait deja nommer une URL invalide plutot que de rester
  // muette ici.
  if (const std::optional<web::Url> parsed = web::parse_url(typed)) {
    url_ = parsed->serialize();
  } else {
    url_ = typed;
  }
  // LE PLAFOND DU FIL, DU COTE DE L'EMETTEUR.
  //
  // ATTENTION : ToEngineDecoder REFUSE un Navigate dont l'url depasse
  // kMaxUrlBytes (wire.cpp:144) et pose frames_.fail(), que FrameReader ne
  // remet JAMAIS a faux (framing.cpp:11) -- le moteur cesse alors de decoder
  // quoi que ce soit. Mesure par la revue finale : un Navigate de 71 688
  // octets fait rendre ZERO octet au feed() du moteur. Une URL trop longue
  // COLLEE dans la barre arretait donc le moteur, en silence, depuis le J1.
  //
  // La regle est « l'App n'emet JAMAIS ce que son pair refuse par contrat » ;
  // c'est la meme que celle qui vient d'etre posee dans start_load(), du cote
  // du moteur.
  //
  // ATTENTION -- GARDE DECLAREE NON DISCRIMINEE, ET LE CONSTAT QUI L'A
  // DEMANDEE EST CONTESTE. Le rapport de tranche annonce qu'« une URL de plus
  // de 64 Kio TAPEE dans la barre tue le moteur » ; sa mesure construit
  // pourtant le Navigate a la main et le donne au decodeur, sans passer par la
  // barre. Or la barre borne son tampon d'edition (urlbar.cpp,
  // kMaxEditBytes = 2048) et navigate_to() n'a qu'un seul appelant de
  // production, la soumission de cette barre : AUCUN chemin de production ne
  // peut franchir kMaxUrlBytes = 65 536 aujourd'hui. Cette garde-ci est donc
  // de la defense de profondeur pour le J3 (ou un script pourra naviguer), et
  // aucun test ne la discrimine -- elle est declaree telle plutot que couverte
  // par un cas complaisant qui appellerait navigate_to() lui-meme.
  // Ce qui EST couvert, c'est la COMPOSITION des deux bornes, par le vrai
  // appelant : browser_the_address_bar_can_never_emit_a_url_the_wire_refuses.
  if (typed.size() > web::kMaxUrlBytes) {
    url_ = "URL invalide : trop longue pour le protocole";
    loading_ = false;
    return;
  }
  send(web::ToEngine{web::Navigate{kTab, typed}});
  loading_ = true;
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
  // de plus pour la bande quand le moteur est mort (tâche 5) OU semble
  // bloqué (tâche 11) -- JAMAIS deux de plus : les deux bandes sont
  // mutuellement exclusives (voir draw_chrome()), et `||` court-circuite
  // avant même d'appeler engine_seems_blocked() dès que error_ n'est pas
  // vide, ce qui est aussi ce qui garde cette méthode bon marché pour ses
  // appelants les plus fréquents (on_mouse(), à chaque clic).
  const int haut = 1;
  const int bas = (!error_.empty() || engine_seems_blocked()) ? 2 : 1;
  const int h = s.h - haut - bas;
  return Rect{0, haut, s.w > 0 ? s.w : 0, h > 0 ? h : 0};
}

bool WebApp::engine_seems_blocked() const {
  // LE MOTEUR A LE DROIT DE BLOQUER (décision 3.3) : `in_seq_ !=
  // echoed_in_seq_` dit qu'AU MOINS un geste attend encore sa réponse --
  // rien à voir avec le silence des trames, qui n'est jamais examiné ici.
  // `now_fn_() - last_progress_` mesure depuis la DERNIÈRE preuve de vie
  // reçue (n'importe quel Status, voir son lambda dans on_io()), jamais
  // depuis une minuterie à nous : cette méthode ne DEMANDE aucun réveil,
  // elle est relue par render()/content_rect()/on_mouse() quand ILS
  // tournent déjà -- voir refresh_ms(), qui ne dépend jamais de son
  // résultat, et le critère 6 du §14.5 que ce découplage protège.
  return in_seq_ != echoed_in_seq_ && (now_fn_() - last_progress_) >= kBlockedThreshold;
}

void WebApp::stop_blocked_engine() {
  // LE SEUL CHEMIN QUI TUE UN MOTEUR BLOQUÉ (§7 de la tâche 11) : jamais un
  // réveil, jamais un délai écoulé tout seul -- uniquement ce clic
  // utilisateur sur [Arrêter]. Le moteur est probablement figé dans un
  // appel bloquant légitime (getaddrinfo, p. ex.) : lui écrire sur le fil
  // ne le réveillerait pas, seul un signal le peut. Même geste que le
  // félon (kill au GROUPE, cf ~WebApp() et le décodage félon d'on_io()), et
  // le même enchaînement SYNCHRONE : on ne compte pas sur un futur
  // on_child_exit() pour faire apparaître la bande -- il pourrait tarder,
  // et un test qui ne fait tourner aucun vrai processus (FauxMoteur, pid=0)
  // ne l'enverrait jamais.
  // ÉQUIVALENCE DE MUTATION DÉCLARÉE ICI, POUR CETTE LIGNE SEULE (campagne
  // de la tâche 11, M6_stop_blocked_engine_skips_the_kill) : la retirer
  // survit à la suite filtrée `browser_`. Vérifié inobservable, PAS
  // supposé : FauxMoteur (tests/test_browser.cpp) rend toujours `pid = 0`,
  // donc `engine_.pid > 0` est faux dans TOUS les cas de ce fichier -- même
  // structure, même limite déjà acceptée pour ~WebApp() et pour le kill du
  // décodage félon d'on_io(), ni l'un ni l'autre non plus vérifiés au
  // niveau unitaire. Ce que l'unitaire ne peut pas voir (un VRAI SIGKILL
  // sur un VRAI processus), la sonde bout-en-bout le voit : tools/verif_
  // moteur_bloque.py tue pour de vrai un moteur SIGSTOPé et vérifie qu'il
  // ne reste pas zombie.
  if (engine_.pid > 0) ::kill(-engine_.pid, SIGKILL);
  error_ = "le moteur a ete arrete (il ne repondait plus)";
  drop_source();
  if (host_ != nullptr) host_->invalidate();
}

void WebApp::on_resize(Size s) {
  size_ = s;
  const Rect c = content_rect(s);
  send(web::ToEngine{web::Viewport{kTab, static_cast<uint16_t>(c.w),
                                   static_cast<uint16_t>(c.h)}});
}

void WebApp::on_key(const KeyEvent& k) {
  // TOUT LE CLAVIER VA A LA SAISIE EN COURS, s'il y en a une : une frappe
  // qui fuirait vers la page pendant qu'on tape une adresse deplacerait
  // son curseur a l'aveugle -- meme raison que Terminal::rename_key()/
  // path_key() n'avalent jamais rien d'autre pendant leur propre mode.
  if (urlbar_.editing()) {
    urlbar_.on_key(k);
    if (std::optional<std::string> submitted = urlbar_.take_submitted()) {
      navigate_to(std::move(*submitted));
    }
    if (host_ != nullptr) host_->invalidate();
    return;
  }

  // CTRL+L : ouvre la saisie EN PLACE, le MEME geste que le clic sur le
  // texte de la barre (§ gestes de la tache 10) -- le raccourci est le
  // double, le clic est la route principale.
  if (k.key == Key::Char && k.ch == U'l' && (k.mods & mod::Ctrl) != 0) {
    urlbar_.begin_edit(url_);
    if (host_ != nullptr) host_->invalidate();
    return;
  }
  if (k.key == Key::F5) {
    reload_page();
    return;
  }
  // ECHAP N'ARRETE QUE PENDANT UN CHARGEMENT (§ gestes) : sinon, il part
  // vers la page comme n'importe quelle autre touche -- une page peut
  // avoir sa propre idee de ce que veut dire Echap.
  if (k.key == Key::Escape && loading_) {
    send(web::ToEngine{web::Stop{kTab}});
    return;
  }
  if ((k.mods & mod::Alt) != 0 && (k.key == Key::Left || k.key == Key::Right)) {
    // RECULER/AVANCER (tache 11). ON NE POSE PAS `loading_ = true` ICI,
    // contrairement a reload_page() : le moteur a le droit d'IGNORER ce
    // message (pile vide, §13) et n'enverra alors aucune grille neuve. Le
    // bouton [Arreter] resterait affiche pour toujours -- un indicateur
    // colle est pire qu'aucun indicateur.
    send(k.key == Key::Left ? web::ToEngine{web::HistoryBack{kTab}}
                            : web::ToEngine{web::HistoryForward{kTab}});
    return;
  }

  ++in_seq_;
  send(web::ToEngine{web::KeyIn{kTab, in_seq_, static_cast<uint16_t>(k.key),
                                k.ch, k.mods}});
}

void WebApp::on_mouse(const MouseEvent& m) {
  // UN CLIC, OU QU'IL SOIT, RESOUT L'EDITION EN COURS AVANT DE ROUTER LE
  // CLIC -- ruling T10-R1 (revue de la tache 10), meme regle que
  // Terminal::on_mouse()/commit_rename() (« un clic, ou qu'il soit, valide
  // le renommage en cours »). Sans elle : cliquer [Recharger]/[x] pendant
  // une saisie agissait sur l'ANCIEN url_ pendant que le tampon restait
  // ouvert ; recliquer le texte ecrasait silencieusement la saisie en
  // cours par un second begin_edit() ; un clic dans le contenu envoyait un
  // web::MouseIn a la page alors que la barre restait visiblement ouverte.
  //
  // ANNULE, PAS VALIDE -- a la difference du renommage de Terminal (une
  // simple etiquette) : valider une adresse a moitie tapee declencherait
  // une VRAIE navigation reseau/fichier, un effet de bord trop lourd pour
  // un clic qui ne visait pas forcement a soumettre. Placee ICI, avant
  // MEME le menu contextuel : les trois cas ci-dessus, et un quatrieme que
  // cette place resout aussi sans rien ecrire de plus (un clic droit dans
  // le contenu pendant une edition ouvrait le menu SANS la refermer),
  // partagent tous la meme reponse plutot que chacun la sienne.
  if (m.action == MouseAction::Press && urlbar_.editing()) {
    urlbar_.cancel_edit();
    if (host_ != nullptr) host_->invalidate();
  }

  // LE MENU CONTEXTUEL PASSE DEVANT TOUT, meme motif que
  // Files::on_mouse() (src/apps/files/files.cpp) : ouvert, il prend le
  // clic ou se referme -- un clic a cote le referme SANS RIEN FAIRE, la
  // sortie qu'on cherche en premier quand on l'a ouvert par erreur.
  if (menu_open_) {
    if (m.action != MouseAction::Press) return;
    const int row = m.y - menu_rect_.y - 1;
    if (m.x > menu_rect_.x && m.x < menu_rect_.x + menu_rect_.w - 1 && row >= 0 &&
        static_cast<size_t>(row) < menu_items_.size() && row < menu_rect_.h - 2) {
      run_context_menu(menu_items_[static_cast<size_t>(row)].cmd);
    }
    menu_open_ = false;
    return;
  }

  // LA BANDE ATTEND UN CLIC (§7) : AUCUNE relance automatique.
  //
  // `== 0`, PAS `>= 0` : ÉQUIVALENCE DE MUTATION DÉCLARÉE ICI (campagne de
  // la tâche 5, M13_mouse_click_ignores_index_check) -- remplacer `== 0`
  // par `>= 0` survit à la suite filtrée, parce que draw_chrome() ne pose
  // AUJOURD'HUI qu'un seul bouton (`{"Recharger"}`) : `hit()` ne peut donc
  // jamais rendre autre chose que -1 ou 0, et les deux formes sont
  // indiscernables tant que ce reste vrai. `== 0` n'est pas un hasard pour
  // autant : la tâche 11 pose `[Attendre] [Arrêter]`, DEUX boutons, et
  // « le clic relance » ne doit alors répondre QUE de l'index qui veut
  // vraiment dire Recharger -- jamais de n'importe quel bouton présent.
  // Ce commentaire est le fil qui relie les deux tâches : si `hit() == 0`
  // devient inexact à la tâche 11 (l'ordre des boutons change), c'est ICI
  // qu'il faut revenir.
  if (!error_.empty()) {
    if (m.action == MouseAction::Press && band_.hit(m.x, m.y) == 0) reload_engine();
    return;
  }

  // LA BANDE D'ATTENTE (tache 11) : atteinte seulement si error_ est vide
  // (la branche ci-dessus vient de rendre la main sinon), donc le moteur
  // est encore, autant qu'on le sache, vivant -- juste sans reponse a un
  // geste depuis kBlockedThreshold. DEUX boutons, UN SEUL qui agit :
  // [Attendre] (index 0) ne fait RIEN -- il n'existe que pour offrir un
  // choix explicite plutot que de laisser la bande muette -- et JAMAIS
  // aucune tuerie automatique (§7) : seul l'index 1, [Arreter], appelle
  // stop_blocked_engine(). Meme motif que la garde `== 0` du bloc
  // precedent : un index qui rate (-1, ou 0) ne fait rien de plus qu'
  // avaler le clic.
  if (engine_seems_blocked()) {
    if (m.action == MouseAction::Press && wait_band_.hit(m.x, m.y) == 1) {
      stop_blocked_engine();
    }
    return;
  }

  // LA BARRE D'URL (rangée 0) -- SOURIS D'ABORD (tâche 10) : un clic ICI
  // n'atteint jamais le moteur, même s'il tombe hors de tout bouton
  // reconnu (Hit::None), pour la même raison que le chrome ne laisse
  // jamais fuir un geste vers la page (§6.5).
  if (m.action == MouseAction::Press) {
    switch (urlbar_.hit(m.x, m.y)) {
      case UrlBar::Hit::Text:
        urlbar_.begin_edit(url_);
        if (host_ != nullptr) host_->invalidate();
        return;
      case UrlBar::Hit::Back:
        send(web::ToEngine{web::HistoryBack{kTab}});
        return;
      case UrlBar::Hit::Forward:
        send(web::ToEngine{web::HistoryForward{kTab}});
        return;
      case UrlBar::Hit::Reload:
        reload_page();
        return;
      case UrlBar::Hit::Stop:
        send(web::ToEngine{web::Stop{kTab}});
        return;
      case UrlBar::Hit::None:
        break;
    }
  }

  const Rect c = content_rect(size_);
  if (!c.contains(m.x, m.y)) return;

  // LE BOUTON DROIT DANS LE VIEWPORT OUVRE LE MENU CONTEXTUEL (souris
  // d'abord, § gestes de la tache 10) : `button == 2`, meme convention que
  // Files::on_mouse()/Session (files.cpp, session.cpp).
  if (m.action == MouseAction::Press && m.button == 2) {
    open_context_menu(m.x, m.y);
    return;
  }

  ++in_seq_;
  // ATTENTION -- LES DEUX COORDONNEES SONT TRANSLATEES, ET `m.x` NE L'ETAIT
  // PAS. Elle partait BRUTE pendant que `m.y` recevait `- c.y`, et c'etait
  // correct SEULEMENT parce que content_rect() rend `Rect{0, haut, ...}` :
  // rien ne le disait, rien ne le gardait, et depuis la tache 11 c'est cette
  // coordonnee qui decide QUEL LIEN est active. Une gouttiere ou une barre de
  // defilement a gauche decalerait tous les clics sans qu'aucun cas ne le
  // voie -- ils cliquent tous en `x` petit.
  send(web::ToEngine{web::MouseIn{kTab, in_seq_, static_cast<uint8_t>(m.action),
                                  m.button, static_cast<uint16_t>(m.x - c.x),
                                  static_cast<uint16_t>(m.y - c.y), m.mods}});
}

std::vector<WebApp::ContextMenuItem> WebApp::context_menu_items() const {
  // L'ORDRE EST CELUI DU TABLEAU DE GESTES DU BRIEF. « Arreter » n'APPARAIT
  // QUE PENDANT UN CHARGEMENT -- meme motif que Files::menu_items() pour
  // « Arreter le travail » (files.cpp) : une entree visible en permanence
  // mais sans effet les trois quarts du temps use la confiance qu'on met
  // dans les autres.
  std::vector<ContextMenuItem> items;
  items.push_back({ContextMenuItem::Cmd::Back, "Reculer", "Alt+gauche"});
  items.push_back({ContextMenuItem::Cmd::Forward, "Avancer", "Alt+droite"});
  items.push_back({ContextMenuItem::Cmd::Reload, "Recharger", "F5"});
  if (loading_) items.push_back({ContextMenuItem::Cmd::Stop, "Arreter", "Echap"});
  items.push_back({ContextMenuItem::Cmd::EditAddress, "Modifier l'adresse", "Ctrl+L"});
  return items;
}

void WebApp::open_context_menu(int x, int y) {
  menu_items_ = context_menu_items();
  int widest = 0;
  for (const ContextMenuItem& it : menu_items_) {
    widest = std::max(widest, text_cells(it.label) + 2 + text_cells(it.keys));
  }
  const int w = std::min(std::max(1, size_.w), widest + 4);
  const int h = std::min(std::max(1, size_.h), static_cast<int>(menu_items_.size()) + 2);
  // IL TIENT DANS LA FENETRE, meme raison que Files::open_menu() : ouvert
  // pres d'un bord, il deborderait et la View le couperait.
  const int px = std::min(std::max(0, x), std::max(0, size_.w - w));
  const int py = std::min(std::max(0, y), std::max(0, size_.h - h));
  menu_rect_ = Rect{px, py, w, h};
  menu_open_ = true;
}

void WebApp::draw_context_menu(View v) const {
  if (!menu_open_) return;
  const Style st{Color::def(), Color::def(), attr::Reverse};
  v.fill(menu_rect_, st);
  // Border::Unicode CODE EN DUR -- LE CAS JUMEAU EXACT de la declaration
  // orpheline d'UrlBar::draw() (urlbar.cpp, la branche `ascii_only_`) :
  // meme raison (aucune App ne recoit le profil de sortie du client),
  // meme limitation preexistante que Files::draw_menu()
  // (apps/files/files.cpp:264, le meme `Border::Unicode` en dur).
  v.box(menu_rect_, Border::Unicode, st);

  const int x = menu_rect_.x + 1;
  const int room = menu_rect_.w - 2;
  for (size_t i = 0; i < menu_items_.size(); ++i) {
    const int y = menu_rect_.y + 1 + static_cast<int>(i);
    if (y >= menu_rect_.y + menu_rect_.h - 1) break;
    const ContextMenuItem& it = menu_items_[i];
    v.text(x, y, it.label, st);
    // LE RACCOURCI CALE A DROITE : « raccourcis affiches en face », la
    // clause du brief qui donne son nom au motif maison.
    Style keys = st;
    keys.attrs |= attr::Dim;
    const int kw = text_cells(it.keys);
    if (kw > 0 && kw < room) v.text(menu_rect_.x + menu_rect_.w - 1 - kw, y, it.keys, keys);
  }
}

void WebApp::run_context_menu(ContextMenuItem::Cmd cmd) {
  switch (cmd) {
    case ContextMenuItem::Cmd::Back:
      send(web::ToEngine{web::HistoryBack{kTab}});
      return;
    case ContextMenuItem::Cmd::Forward:
      send(web::ToEngine{web::HistoryForward{kTab}});
      return;
    case ContextMenuItem::Cmd::Reload:
      reload_page();
      return;
    case ContextMenuItem::Cmd::Stop:
      send(web::ToEngine{web::Stop{kTab}});
      return;
    case ContextMenuItem::Cmd::EditAddress:
      urlbar_.begin_edit(url_);
      return;
  }
}

IoStatus WebApp::on_io(uint64_t token, uint32_t events) {
  if (token != token_) return IoStatus::Ok;

  if ((events & EPOLLOUT) != 0) pump_out();

  if ((events & EPOLLIN) != 0) {
    char buf[64 * 1024];
    // LA BOUCLE VIT DANS common/drain.hpp, ET C'EST LE CORRECTIF (revue
    // finale, C1) : écrite ici à la main, elle ne consultait jamais
    // `dec_.failed()`, donc un moteur félon qui écrit sans fin ne rendait
    // jamais EAGAIN et le démon ne revenait JAMAIS à son epoll. Voir
    // l'en-tête pour la mesure. `DrainOutcome::Error` n'est toujours pas
    // déclaré ici -- même comportement qu'avant, la mort du pair sur un
    // socketpair AF_UNIX arrive par EPOLLHUP, signalé quel que soit le
    // masque.
    const DrainOutcome fin = drain_into(engine_.sock.get(), dec_, buf, sizeof buf);
    if (fin == DrainOutcome::Closed) events |= EPOLLHUP;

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
                       //
                       // served_, LUI, SE POSE ICI, PAS DANS render() : ce
                       // champ répond à une question différente d'ack_due_
                       // (« ce moteur a-t-il fait quelque chose d'utile »,
                       // pas « cette trame précise a-t-elle été montrée »).
                       // Le poser dans render() a un défaut réel, trouvé par
                       // browser_a_fruitful_engine_does_not_shield_a_later_
                       // sterile_one : have_grid_ ne redevient JAMAIS faux
                       // (§7, pas d'écran blanc), donc render() re-peint la
                       // DERNIÈRE grille connue -- celle d'un moteur mort
                       // depuis longtemps -- à CHAQUE trame suivante, y
                       // compris pour un moteur tout neuf qui n'a lui-même
                       // encore rien envoyé. Un `served_ = true` posé là
                       // resterait vrai pour toujours dès la première
                       // grille de toute la vie de la fenêtre, et
                       // EngineRestartBudget ne bornerait plus jamais rien.
                       // Ici, la réception vient TOUJOURS du décodeur de
                       // l'engine EN VIE (dec_ est réinitialisé à chaque
                       // reload_engine()), donc c'est la seule affectation
                       // qui ne peut pas être polluée par un moteur
                       // précédent.
                       served_ = true;

                       // LOADING_ RETOMBE ICI, PAS DANS render() : une
                       // grille recue est le signal que le moteur a
                       // termine ce qu'il faisait pour repondre au dernier
                       // Navigate -- la barre d'URL n'a plus de raison de
                       // montrer [x] (Stop) tant qu'aucune nouvelle
                       // navigation n'a ete demandee.
                       loading_ = false;
                     },
                     [&](const web::Status& s) {
                       title_ = s.title;
                       // LA BARRE DE TITRE DE LA FENETRE SUIT LA PAGE
                       // (tache 11) : troisieme site mort, host_->
                       // set_title() n'etait appele qu'une fois, a
                       // attach(), avec la constante "Navigateur".
                       if (host_ != nullptr) host_->set_title(title_);
                       url_ = s.url;
                       echoed_in_seq_ = s.in_seq;

                       // N'IMPORTE QUEL Status EST UNE PREUVE DE VIE
                       // (tache 11) : le moteur a du executer du code pour
                       // le produire, donc il n'est structurellement PAS
                       // bloque a cet instant, meme si echoed_in_seq_ ne
                       // rattrape pas encore le dernier geste envoye. C'est
                       // ce qui efface la bande d'attente des qu'un moteur
                       // fige repart, SANS exiger un rattrapage complet --
                       // voir engine_seems_blocked() et le cas
                       // browser_waiting_band_disappears_when_the_echo_
                       // resumes.
                       last_progress_ = now_fn_();

                       // served_ S'ETEND ICI (decision de la tache 11,
                       // laissee en suspens par la tache 5 -- voir le
                       // commentaire du membre dans browser.hpp) : un geste
                       // ECHOE prouve que ce moteur fonctionne, exactement
                       // comme un Grid le prouve, MEME s'il ne peint
                       // jamais rien -- le cas d'un moteur legitimement
                       // bloque sur un DNS lent (droit reconnu, decision
                       // 3.3) qu'on tue ensuite via [Arreter]. `!= 0` EST
                       // LA GARDE QUI COMPTE : in_seq_ commence a 1 pour le
                       // premier geste REEL (browser.hpp: `++in_seq_`
                       // precede toujours l'envoi), donc un Status qui
                       // n'echo encore RIEN (0, la valeur initiale des deux
                       // cotes) ne credite personne -- meme motif que
                       // `ack_due_ == 0` plus bas : aucun geste reel ne
                       // porte ce numero.
                       if (s.in_seq != 0) served_ = true;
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
  // CETTE SÉQUENCE EST DÉSORMAIS CRÉDITÉE : render() ne la ré-armera plus.
  acked_seq_ = seq;
  send(web::ToEngine{web::Credit{kTab, seq}});
}

int WebApp::refresh_ms() const {
  // -1 AU REPOS, et c'est un critère de fin du jalon. Le seul réveil que ce
  // navigateur demande est celui qui lui sert à rendre son crédit (tâche 4) :
  // court (kCreditWakeMs), et seulement tant qu'une grille reçue attend son
  // accusé de réception.
  //
  // ⚠️ VOLONTAIREMENT INDIFFÉRENT À engine_seems_blocked() (tâche 11) : la
  // bande d'attente ne coûte AUCUN réveil supplémentaire, ni ici ni
  // ailleurs. Elle se décide dans render()/content_rect()/on_mouse(),
  // relus sur l'horloge (now_fn_()) uniquement quand CES méthodes tournent
  // déjà pour une tout autre raison -- le plancher d'une seconde que
  // Session::refresh_delay_ms() impose de toute façon (daemon/session.cpp,
  // « best = 1000 »). Ajouter kBlockedThreshold, ou tout autre délai, à ce
  // qui suit ferait tourner le démon ENTIER à ce réveil, POUR TOUJOURS
  // (Session::refresh_delay_ms() prend le MINIMUM sur toutes les fenêtres) :
  // exactement le piège que le critère 6 du §14.5 mesure, et qu'un
  // navigateur qui coderait « au bout de 10 s » avec une minuterie neuve
  // s'y ferait prendre tout droit.
  return ack_due_ != 0 ? kCreditWakeMs : -1;
}

void WebApp::draw_chrome(View v) {
  // LA BARRE D'URL (tache 10) : layout() recalcule ici une geometrie PURE
  // a chaque render() -- meme discipline que content_rect() et band_ plus
  // bas -- et on_key()/on_mouse() ne font que relire le resultat du
  // dernier appel (voir urlbar.hpp).
  urlbar_.layout(Rect{0, 0, v.w(), 1});
  urlbar_.draw(v, url_, loading_);

  const int y = v.h() - 1;
  if (y > 0) {
    const Style etat{Color::def(), Color::def(), attr::Dim};
    v.fill(Rect{0, y, v.w(), 1}, etat);
    v.text(1, y, error_.empty() ? title_ : error_, etat);
  }

  // LA BANDE : une rangée AU-DESSUS de la ligne d'état, réservée par
  // content_rect() dès que error_ n'est plus vide (bas=2, tâche 3). Layout()
  // recalcule ici une géométrie PURE à chaque render() -- même discipline
  // que content_rect() -- et on_mouse() ne fait que relire son résultat.
  // Pas d'écran blanc, pas de relance automatique : le clic sur [Recharger]
  // est le SEUL chemin.
  if (!error_.empty() && v.h() >= 2) {
    band_.layout(Rect{0, v.h() - 2, v.w(), 1}, error_, {"Recharger"});
    band_.draw(v);
  } else if (engine_seems_blocked() && v.h() >= 2) {
    // LA BANDE D'ATTENTE (tache 11) : MEME RANGEE, jamais peinte EN MEME
    // TEMPS que band_ ci-dessus -- les deux etats sont mutuellement
    // exclusifs (error_ vide est une precondition d'engine_seems_blocked()
    // pour qui compte, voir son commentaire). L'ORDRE DES LIBELLES EST
    // CELUI DE L'ECRAN : layout() colle le DERNIER de la liste au bord
    // droit (band.hpp), donc {"Attendre", "Arreter"} peint bien
    // « [ Attendre ] [ Arreter ] », Arreter a droite -- l'index que
    // on_mouse() attend (1) pour agir.
    wait_band_.layout(Rect{0, v.h() - 2, v.w(), 1},
                      "le moteur ne repond plus aux gestes", {"Attendre", "Arreter"});
    wait_band_.draw(v);
  }
}

void WebApp::render(View v) {
  draw_chrome(v);

  if (have_grid_) {
    const Rect c = content_rect(Size{v.w(), v.h()});
    if (c.h > 0 && c.w > 0) {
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

      // POSE L'ACQUITTEMENT, N'ÉCRIT RIEN. La trame que le démon compose en
      // ce moment même contient désormais cette grille ; c'est ÇA qu'on
      // acquitte, et c'est pour cela que le crédit ne peut pas partir
      // d'ici : render() ne doit toucher ni au disque ni au réseau.
      //
      // served_ NE SE POSE PAS ICI (voir le commentaire du lambda Grid dans
      // on_io()) : have_grid_ ne redevient jamais faux, donc render()
      // re-peint la dernière grille connue à CHAQUE trame -- y compris pour
      // un moteur tout neuf qui n'a lui-même encore rien envoyé. Le poser
      // ici marquerait à tort CE moteur comme ayant servi, pour toujours,
      // dès qu'un seul moteur -- n'importe lequel, même un lointain
      // prédécesseur -- a un jour peint quelque chose.
      // ⚠️ SEULEMENT SI CETTE SÉQUENCE-LÀ N'A PAS DÉJÀ ÉTÉ CRÉDITÉE
      // (revue finale, C1 de la tranche 3). Ré-armer inconditionnellement
      // faisait tourner le démon ENTIER à 30 Hz pour toujours, y compris
      // après la mort du moteur : have_grid_ ne redevient jamais faux, donc
      // render() re-peint la dernière grille connue à chaque trame, et
      // chacune redemandait son crédit. Voir acked_seq_ (browser.hpp).
      if (grid_.seq != acked_seq_) ack_due_ = grid_.seq;
    }
  }

  // LE MENU CONTEXTUEL, PAR-DESSUS TOUT LE RESTE -- y compris la page,
  // jamais l'inverse : peint AVANT lui, la boucle de contenu ci-dessus
  // l'effacerait des qu'elle recouvre son emplacement. Dessine que
  // have_grid_ soit vrai ou non : un clic droit peut arriver avant la
  // toute premiere grille.
  draw_context_menu(v);
}

bool WebApp::wants_cursor(Pos& out) const {
  // PENDANT L'EDITION DE L'ADRESSE, LE CURSEUR EST DANS LA BARRE, au bout
  // de ce qu'on tape -- meme convention que Terminal::wants_cursor() pour
  // Mode::EditingPath (apps/terminal.cpp) : une saisie sans curseur a
  // l'air d'une application figee.
  return urlbar_.cursor(out);
}

}  // namespace sshos
