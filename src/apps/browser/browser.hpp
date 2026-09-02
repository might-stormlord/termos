#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "app/app.hpp"
#include "apps/browser/band.hpp"
#include "apps/browser/spawn.hpp"
#include "apps/browser/urlbar.hpp"
#include "common/outqueue.hpp"
#include "web/wire/wire.hpp"

namespace sshos {

// L'APPLICATION MINCE. Elle envoie des URL et des entrées, elle reçoit une
// grille de cellules, et elle possède le chrome.
//
// LE CHROME LUI APPARTIENT, ET C'EST LA DÉCISION QUI COMPTE (§6.5) : barre
// d'URL, ligne d'état, bande d'erreur doivent rester vivantes et CLIQUABLES
// quand le moteur est mort ou bloqué. Un bouton « Recharger » dessiné par le
// processus qu'il doit relancer ne sert à rien. Le fil ne transporte que la
// zone de contenu, et une page ne peut donc STRUCTURELLEMENT pas peindre
// par-dessus le chrome : le blit se fait dans v.sub(content_rect).
class WebApp : public App {
 public:
  // LE LANCEUR EST TOUJOURS INJECTÉ, sans valeur par défaut, et ce n'est pas
  // du purisme : le chemin du binaire vient de daemon_exe_path(), qui vit
  // dans daemon/. Or AUCUNE application de ce projet n'inclut daemon/ --
  // vérifié : apps/ inclut apps, vt, render, common, app, pty et input, et
  // rien d'autre. C'est donc le CATALOGUE qui fournit le lanceur réel, lui
  // qui porte déjà la seule entorse délibérée à la règle de dépendance et qui
  // le dit en toutes lettres dans son propre commentaire.
  //
  // Effet de bord heureux : il n'existe plus de branche « lanceur absent »,
  // donc plus de branche qu'aucun test ne couvre.
  // `now` EST LA SECONDE COUTURE D'INJECTION (tache 11), et son defaut
  // (l'horloge REELLE) est deliberement un POINTEUR DE FONCTION, jamais un
  // objet global : un `static const RealPlatform` a portee de fichier
  // construirait un constructeur global non trivial (vtable oblige) --
  // exactement ce que §4 des contraintes interdit sous src/apps/browser/.
  // MEME PATRON QUE UpdateService (src/shell/update_service.hpp), mais SANS
  // le type Platform : le brancher ici obligerait CatalogEntry::make (un
  // simple pointeur de fonction SANS capture, app/catalog.hpp) a apprendre a
  // fournir un Platform, ce qu'aucune tache ne demande. Voir
  // engine_seems_blocked() (browser.cpp) pour ce que cette horloge sert a
  // mesurer, et son commentaire pour ce qu'elle NE sert PAS a faire (aucun
  // reveil n'en depend -- voir refresh_ms()).
  explicit WebApp(std::function<EngineProc()> launcher,
                  std::function<std::chrono::steady_clock::time_point()> now =
                      std::chrono::steady_clock::now);
  ~WebApp() override;

  void attach(Host& host) override;
  void render(View v) override;
  void on_key(const KeyEvent& k) override;
  void on_mouse(const MouseEvent& m) override;
  void on_resize(Size s) override;
  IoStatus on_io(uint64_t token, uint32_t events) override;
  void on_child_exit(int status) override;
  void on_refresh() override;
  int refresh_ms() const override;
  bool wants_cursor(Pos& out) const override;

  Size min_size() const override { return {24, 6}; }

  // Geometrie memorisee de la bande d'erreur, telle que le DERNIER render()
  // l'a posee -- pour qu'un test puisse trouver ou cliquer sans redevoir la
  // recalculer a la main (voir band.hpp : layout() calcule une fois, tout
  // le reste relit).
  const ErrorBand& band_for_tests() const { return band_; }

  // MEME MOTIF, POUR LA BARRE D'URL (tache 10) : geometrie memorisee par le
  // DERNIER draw_chrome(), relue par les tests sans avoir a la recalculer.
  const UrlBar& urlbar_for_tests() const { return urlbar_; }

  // VRAI ENTRE L'ENVOI D'UN Navigate ET LA PREMIERE Grid QUI SUIT (voir
  // on_io(), le lambda Grid) -- c'est ce qui decide si le bouton [x] de la
  // barre d'URL est peint (§ gestes de la tache 10 : "seulement pendant un
  // chargement").
  bool loading_for_tests() const { return loading_; }

  // LE MENU CONTEXTUEL (bouton droit dans le viewport, tache 10) -- meme
  // motif de test que Files::menu_open_for_tests()/menu_rect_for_tests()
  // (src/apps/files/files.hpp).
  bool menu_open_for_tests() const { return menu_open_; }
  const Rect& menu_rect_for_tests() const { return menu_rect_; }

  // LA ZONE DE CONTENU COURANTE, pour qu'un test puisse viser un clic
  // dedans sans redupliquer le calcul de content_rect() (voir son
  // commentaire : une seule fonction doit connaitre cette geometrie).
  Rect content_rect_for_tests() const { return content_rect(size_); }

 private:
  // LE MENU CONTEXTUEL (bouton droit dans le viewport) -- meme motif que
  // Files::open_menu()/draw_menu()/run_menu() (src/apps/files/files.cpp),
  // simplifie : pas de recherche, une poignee d'entrees fixes.
  //
  // ATTENTION -- IL EST REDEVENU PRIVE, ET AVEC LUI L'ACCESSEUR
  // run_context_menu_for_tests(). La tache 11 les avait rendus publics avec
  // pour justification « sans cet accesseur, l'entree Back/Forward du menu
  // resterait morte ET sans cas ». C'ETAIT FAUX, et la preuve etait dans le
  // meme fichier de tests, 800 lignes plus haut :
  // browser_choosing_reload_from_the_context_menu_reloads_the_page fait le
  // chemin COMPLET -- clic droit, render(), recherche de l'etiquette DANS LA
  // SURFACE PEINTE, clic sur la ligne. Le meme motif couvre « Reculer » et
  // « Avancer ». Un test qui appelle la methode elle-meme ne teste jamais son
  // appelant (§9 bis de docs/REPRISE.md, defaut n° 10) -- et ce jalon cite
  // cette phrase AILLEURS pour refuser un pont d'objet hote.
  struct ContextMenuItem {
    enum class Cmd { Back, Forward, Reload, Stop, EditAddress };
    Cmd cmd;
    std::string label;
    std::string keys;
  };


  void start_engine();
  void send(const web::ToEngine& m);
  void pump_out();
  void rearm(bool want_write);
  void draw_chrome(View v);

  // LE CLIC SUR [Recharger] : le SEUL chemin qui relance un moteur. Jamais
  // appelée depuis un chemin de mort (protocole félon, EPOLLHUP/ERR, fin de
  // l'enfant) -- §7 est explicite : « pas de relance automatique ».
  void reload_engine();

  // RECHARGE LA PAGE COURANTE SANS RELANCER LE MOTEUR (bouton [Recharger]
  // de la barre d'URL, ou F5) : contrairement a reload_engine() ci-dessus,
  // le moteur est toujours vivant ici -- on lui redemande juste la MEME
  // URL. send() garde deja la porte fermee si error_ n'est pas vide, donc
  // ce chemin ne fait rien si le moteur vient de mourir entre le dernier
  // render() et ce clic.
  void reload_page();

  // LE MOTEUR NE REPOND PLUS AUX GESTES DEPUIS kBlockedThreshold (tache 11,
  // browser.cpp) : PAS une anomalie tant que ca reste faux -- le moteur A
  // LE DROIT de bloquer (decision 3.3). Requete PURE, jamais de minuterie a
  // elle : voir son commentaire dans browser.cpp, et refresh_ms() plus bas,
  // qui ne depend JAMAIS de cette methode.
  [[nodiscard]] bool engine_seems_blocked() const;

  // LE CLIC SUR [Arreter] DE LA BANDE D'ATTENTE : LE SEUL CHEMIN QUI TUE UN
  // MOTEUR BLOQUE (§7). Voir son commentaire dans browser.cpp.
  void stop_blocked_engine();

  // UNE NOUVELLE ADRESSE, TAPEE PAR L'UTILISATEUR (barre d'URL, tache 10).
  // serialize() NORMALISE CE QUE LA BARRE AFFICHE ENSUITE -- voir le
  // rapport de la tache 10 et le paragraphe orpheline-declaree retire de
  // web/url/url.hpp -- mais le moteur refait sa PROPRE analyse avec la
  // vraie URL de base de l'onglet (web/renderer/renderer.cpp) et c'est SON
  // resultat qui fait foi pour la navigation elle-meme : ceci n'est qu'un
  // affichage, jamais un filtre. Une saisie que cette classe ne sait pas
  // analyser (pas de base ici) part quand meme au moteur tel quel, qui sait
  // deja nommer une URL invalide ("URL invalide : ...") plutot que de
  // rester muette.
  void navigate_to(std::string typed);

  std::vector<ContextMenuItem> context_menu_items() const;
  void open_context_menu(int x, int y);
  void draw_context_menu(View v) const;
  void run_context_menu(ContextMenuItem::Cmd cmd);

  // RETIRE LA SURVEILLANCE DU SOCKET DU MOTEUR, et rend le jeton NEUTRE
  // (0) : appelée par les TROIS chemins de mort du moteur (protocole
  // félon, EPOLLHUP/ERR, fin de l'enfant). Idempotente -- host_->unwatch()
  // tolère un jeton inconnu, et la garde `token_ == 0` évite même de le
  // lui demander une seconde fois. SANS CET APPEL, l'epoll DE NIVEAU du
  // démon continuerait de signaler EPOLLHUP pour ce descripteur -- quel
  // que soit le masque enregistré -- et ferait tourner le démon ENTIER à
  // 100 % d'un cœur, en silence, tant que la fenêtre reste ouverte.
  void drop_source();

  // UNE SEULE DÉFINITION DE LA GÉOMÉTRIE, et elle prend une Size, pas une
  // View : render(), on_resize() et on_mouse() en ont besoin, et seul le
  // premier a une View sous la main. Deux calculs de la même géométrie sont
  // exactement la faute qui a rendu un bouton de Modal incliquable le 20 août
  // 2026 -- draw() et hit() doivent lire LE MÊME rectangle.
  Rect content_rect(Size s) const;

  // MÊME FORME que sshos::RestartBudget (src/client/restart.hpp) -- deux
  // méthodes, le compte des allers-retours STÉRILES seulement, une session
  // qui a servi le remet à zéro -- mais PAS la même classe : l'inclure
  // depuis apps/browser créerait une arête apps/browser -> client qu'aucune
  // règle de couches.py n'attend, et qui rendrait fausse l'énumération
  // vérifiée en tête de ce fichier (« apps/ inclut apps, vt, render,
  // common, app, pty et input, et rien d'autre »). Le client SSH qui rejoue
  // son démarrage après un détachement et un moteur web qui redémarre dans
  // SA fenêtre n'ont rien à se dire ; ils partagent une DISCIPLINE, pas un
  // type.
  class EngineRestartBudget {
   public:
    explicit EngineRestartBudget(int max_sterile = 2) : max_(max_sterile) {}

    // Voir RestartBudget::allow() : une session FRUCTUEUSE remet le compte
    // à zéro, jamais rationnée elle-même ; ce qui est borné, c'est l'aller-
    // retour STÉRILE consécutif.
    [[nodiscard]] bool allow(bool fruitful) {
      if (fruitful) {
        sterile_ = 0;
        return true;
      }
      ++sterile_;
      return sterile_ < max_;
    }

   private:
    int max_;
    int sterile_ = 0;
  };

  std::function<EngineProc()> launcher_;
  Host* host_ = nullptr;
  EngineProc engine_;
  uint64_t token_ = 0;
  bool watching_write_ = false;

  web::FromEngineDecoder dec_;
  OutQueue out_;

  web::Grid grid_;
  bool have_grid_ = false;
  std::string url_ = "file:///etc/os-release";
  std::string title_;
  uint32_t in_seq_ = 0;
  uint32_t echoed_in_seq_ = 0;
  Size size_{80, 24};
  std::string error_;   // vide tant que le moteur vit

  // LA BANDE D'ERREUR (tâche 5) : posée par draw_chrome() à chaque render()
  // tant que error_ n'est pas vide, relue par on_mouse() pour le clic sur
  // [Recharger]. Même discipline que content_rect() -- layout() recalcule à
  // chaque appel une géométrie PURE, hit() ne fait que relire le résultat
  // du dernier appel.
  ErrorBand band_;
  EngineRestartBudget restarts_;

  // LA BANDE D'ATTENTE (tache 11) : meme discipline que band_ ci-dessus,
  // mais une instance SEPAREE -- error_ vide et engine_seems_blocked() vrai
  // sont l'unique condition qui la peint, jamais en meme temps que band_
  // (voir draw_chrome()).
  ErrorBand wait_band_;

  // L'HORLOGE INJECTEE (tache 11) : voir le commentaire du constructeur.
  std::function<std::chrono::steady_clock::time_point()> now_fn_;

  // LA DERNIERE PREUVE DE VIE RECUE DU MOTEUR EN COURS : posee a chaque
  // Status (n'importe lequel, voir le lambda Status d'on_io()) et remise a
  // l'instant du demarrage par start_engine() -- un moteur tout neuf a
  // droit a kBlockedThreshold complet avant d'etre soupconne, meme s'il n'a
  // encore rien dit. engine_seems_blocked() la compare a now_fn_().
  std::chrono::steady_clock::time_point last_progress_{};

  // LA BARRE D'URL (tache 10) -- meme discipline. ascii_only reste a son
  // defaut (false, glyphes Unicode) : voir la declaration ORPHELINE
  // complete dans urlbar.cpp (UrlBar::draw(), la branche `ascii_only_`) --
  // ni Host ni HostImpl n'exposent aujourd'hui le profil de sortie reel du
  // client a une App, canal absent depuis le jalon 4, pour toute App.
  UrlBar urlbar_;

  // VRAI ENTRE L'ENVOI D'UN Navigate ET LA PREMIERE Grid RECUE ENSUITE :
  // voir le lambda Grid dans on_io(), qui le repose a faux des qu'une
  // grille arrive. C'est ce qui decide si la barre d'URL peint [Recharger]
  // ou [x] (Stop) -- jamais peints ensemble, jamais un bouton qui ne fait
  // rien.
  bool loading_ = false;

  // LE MENU CONTEXTUEL DU CHROME (bouton droit dans le viewport).
  bool menu_open_ = false;
  Rect menu_rect_{};
  std::vector<ContextMenuItem> menu_items_;

  // CE MOTEUR-CI (celui qui tourne EN CE MOMENT) A-T-IL SERVI : au moins
  // une grille REÇUE DE LUI depuis qu'il a démarré, OU AU MOINS UN GESTE
  // ÉCHOÉ (voir plus bas -- décision de la tâche 11). Remis à faux par
  // start_engine(), posé à vrai dans on_io() dès qu'une Grid arrive --
  // PAS dans render(). Ce dernier point n'est pas cosmétique : have_grid_
  // ne redevient jamais faux (§7, pas d'écran blanc), donc render() re-
  // peint la DERNIÈRE grille connue à chaque trame, y compris pour un
  // moteur tout neuf qui n'a lui-même encore rien envoyé. Un `served_`
  // posé à la peinture resterait donc vrai pour toujours dès la toute
  // première grille de la vie de la fenêtre, et EngineRestartBudget ne
  // bornerait plus jamais rien -- défaut réel, trouvé par
  // browser_a_fruitful_engine_does_not_shield_a_later_sterile_one. La
  // réception, elle, vient toujours du décodeur de l'engine EN VIE
  // (dec_ est réinitialisé à chaque reload_engine()), donc elle ne peut
  // pas être polluée par un moteur précédent.
  //
  // DÉCISION DE LA TÂCHE 11, EXPLICITEMENT LAISSÉE EN SUSPENS PAR LA
  // TÂCHE 5 (qui ne posait `served_` qu'au Grid, alors que sa propre prose
  // nommait aussi le geste traité) : `served_` se pose ICI AUSSI, dans le
  // lambda Status d'on_io(), dès qu'un écho porte un `in_seq` réel (`!= 0`
  // -- jamais le 0 initial, qui ne correspond à aucun geste envoyé, même
  // motif que `ack_due_ == 0` plus bas : aucun geste réel ne porte ce
  // numéro). RAISON : le moteur A LE DROIT DE BLOQUER (décision 3.3), et un
  // moteur qui a ÉCHOÉ un geste avant de se figer sur un appel bloquant
  // légitime (DNS lent, puis [Arrêter] par l'utilisateur) a PROUVÉ qu'il
  // fonctionne, exactement comme un Grid le prouve -- le compter comme
  // STÉRILE punirait un budget de redémarrage pour un comportement que ce
  // même projet reconnaît comme un droit, pas un défaut. Voir le rapport de
  // la tâche 11 pour l'alternative écartée (ne compter QUE le Grid) et le
  // cas qui distingue les deux :
  // browser_a_gesture_echo_counts_as_service_for_the_restart_budget.
  //
  // reload_engine() lit cette valeur AVANT d'appeler start_engine() :
  // c'est elle qui dit si CE moteur qui vient de mourir a servi, et donc
  // si le prochain aller-retour compte comme fructueux pour restarts_.
  bool served_ = false;

  // LE NUMÉRO DE LA GRILLE PEINTE ET PAS ENCORE ACQUITTÉE, ou 0 si aucune ne
  // l'est. UN uint32_t, PAS UN bool : c'est render() qui le pose -- à la
  // séquence qu'il vient de peindre --, jamais on_io() à la réception. Une
  // grille reçue entre le render() qui a posé ce numéro et on_refresh() qui
  // l'acquitte ne doit RIEN changer à ce qui part : sans ce détail, le
  // démon créditerait une trame que l'utilisateur n'a jamais vue, et le
  // moteur recevrait l'autorisation d'en émettre une de plus pour rien.
  //
  // `ack_due_ == 0` VEUT DIRE « RIEN À FAIRE », ce qui ne tient que parce
  // qu'aucune grille ne porte le numéro 0 : compose() (côté moteur) fait
  // `++st.seq` avant d'écrire, donc la toute première grille porte 1. Deux
  // gardes distinctes, pas une seule (corrigé en ronde de correction 1,
  // T4-R2 -- la première rédaction de ce commentaire en citait une qui ne
  // couvrait que la moitié du problème) : web_renderer_sequence_numbers_
  // never_repeat garde la CROISSANCE (deux grilles ne portent jamais le
  // même numéro), et c'est l'assertion `REQUIRE(g0->seq != 0)` de ce même
  // cas, sur la toute première grille jamais composée, qui garde le POINT
  // DE DÉPART. Le jour où quelqu'un fait repartir `seq` de zéro, le premier
  // repeint de chaque page ne sera jamais acquitté et le navigateur se
  // figera après une trame.
  //
  // refresh_ms() s'en sert pour demander un réveil COURT (kCreditWakeMs) le
  // temps d'émettre le crédit du tour précédent ; on_refresh() le remet à
  // zéro AVANT de tenter l'envoi, jamais après (voir son commentaire) --
  // sans quoi un moteur mort ou un tube plein ferait tourner le démon ENTIER
  // à un réveil par milliseconde, pour toujours (Session::refresh_delay_ms()
  // prend le MINIMUM sur toutes les fenêtres).
  uint32_t ack_due_ = 0;

  // LA DERNIÈRE SÉQUENCE RÉELLEMENT CRÉDITÉE, ou 0 si aucune ne l'est
  // encore. C'EST LE CORRECTIF DU RÉVEIL PÉRIODIQUE (revue finale du jalon
  // 1, C1 de la tranche 3) : render() reposait `ack_due_ = grid_.seq`
  // INCONDITIONNELLEMENT, à chaque composition, et `have_grid_` ne redevient
  // JAMAIS faux (§7, pas d'écran blanc). La boucle se refermait entièrement
  // à l'intérieur du démon -- armer -> réveil -> render -> ré-armer --, pour
  // toujours :
  //
  //   render()   -> ack_due_ = 7
  //   refresh_ms()-> 1 ms (Session::refresh_delay_ms prend le MINIMUM)
  //   on_refresh()-> envoie Credit{0,7}, ack_due_ = 0
  //   render()   -> ack_due_ = 7 ... et on recommence
  //
  // Mesuré : 30 réveils/s pour le démon ET pour le moteur, contre 1/s pour
  // un bureau nu, sans qu'aucun geste ne parte -- ET ÇA PERSISTAIT APRÈS UN
  // `kill -9` DU MOTEUR, c'est-à-dire exactement l'état que le critère 6 du
  // §14.5 mesure. La fenêtre minimisée retombait, elle, à 1/s : la seule
  // différence était que Session::render() saute les fenêtres minimisées,
  // donc que WebApp::render() ne ré-armait plus.
  //
  // La sémantique du §6.4 est intacte : le crédit part toujours APRÈS que
  // le démon a composé une trame contenant la grille. Ce qui disparaît,
  // c'est le crédit de la DEUXIÈME composition de la MÊME grille.
  //
  // ⚠️ REMIS À ZÉRO PAR start_engine(), comme served_ et last_progress_ :
  // un moteur neuf repart de `seq = 1`, et une valeur héritée du moteur
  // précédent pourrait coïncider avec elle -- la toute première grille du
  // moteur neuf ne serait alors jamais créditée, et le navigateur se
  // figerait après une trame.
  uint32_t acked_seq_ = 0;
};

}  // namespace sshos
