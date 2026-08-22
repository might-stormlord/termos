#pragma once

#include <functional>
#include <memory>
#include <string>

#include "app/app.hpp"
#include "apps/browser/spawn.hpp"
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
  explicit WebApp(std::function<EngineProc()> launcher);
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

  Size min_size() const override { return {24, 6}; }

 private:
  void start_engine();
  void send(const web::ToEngine& m);
  void pump_out();
  void rearm(bool want_write);
  void draw_chrome(View v);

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
};

}  // namespace sshos
