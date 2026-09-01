#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "web/engine/interrupt.hpp"
#include "web/engine/page.hpp"
#include "web/loader/loader.hpp"
#include "web/url/url.hpp"
#include "web/wire/wire.hpp"

namespace sshos::web {

// LE POINT D'ENTRÉE DU PROCESSUS MOTEUR.
//
// C'est une FONCTION de sshos_core, pas du code dans main.cpp, et la raison
// n'est pas cosmétique : CMakeLists retire main.cpp de la bibliothèque, donc
// rien de ce qui s'y trouve n'est atteignable par la suite de tests. DEUX
// défauts de redémarrage se sont déjà cachés exactement là (le budget
// d'attente d'une seconde, puis le compteur de redémarrages). Tout ce qui
// décide quelque chose doit vivre ailleurs. main.cpp n'a donc qu'une ligne :
// l'appel.
//
// `sock_fd` est le descripteur 3, posé par spawn_engine(). Rend le code de
// sortie du processus : 0 quand le démon a fermé proprement, non nul sinon.
int run_renderer(int sock_fd);

// `<données>/web-journal.log`, ou vide si on ne sait pas où -- le frère de
// `daemon_journal_path()` (src/daemon/journal.hpp), côté MOTEUR : c'est LUI
// qui ouvre ce journal, jamais le démon (voir le commentaire de
// run_renderer() dans renderer.cpp, §7 de la spec).
std::string web_journal_path();

// L'ÉTAT D'UN ONGLET. Depuis la tâche 9 bis, ce n'est plus un bouchon : un
// onglet porte la PAGE chargée (ou nullptr, avant toute navigation), le
// DÉFILEMENT courant, et ce qu'il faut pour annuler un chargement encore en
// vol quand une nouvelle navigation le supersède.
struct TabState {
  uint16_t cols = 0;
  uint16_t rows = 0;
  uint32_t seq = 0;
  uint32_t in_seq = 0;
  std::string url;
  bool dirty = false;

  // LE DOCUMENT CHARGÉ, OU nullptr TANT QU'AUCUNE NAVIGATION N'A ENCORE
  // ABOUTI. `PlainTextPage` aujourd'hui, le document HTML au J2 -- c'est
  // pour cela que ce champ porte l'interface `Page`, jamais le type concret.
  std::unique_ptr<Page> page;

  // L'ORIGINE DE PEINTURE, en rangées depuis le haut du document mis en
  // page. NE DÉCLENCHE JAMAIS layout() : c'est la propriété qui rend le
  // défilement fluide (voir page.hpp). Remis à zéro à chaque nouvelle page
  // chargée -- un défilement d'hier n'a aucun sens sur le document
  // d'aujourd'hui.
  uint32_t scroll = 0;

  // VRAI ENTRE LE MOMENT OÙ UNE PAGE VIENT DE CHANGER (nouveau chargement,
  // ou largeur de viewport modifiée) ET LE PROCHAIN layout() : c'est ce
  // drapeau, consulté une fois par tour dans RendererCore::run(), qui
  // sépare « une page attend sa mise en page » de « le défilement seul a
  // bougé » -- ce dernier ne le pose JAMAIS.
  bool needs_layout = false;

  // LA REQUÊTE DE CHARGEMENT EN COURS, si une navigation a été lancée mais
  // pas encore servie par `Loader::poll()`. Une SECONDE navigation avant
  // que celle-ci ne réponde annule la première (`Loader::cancel()`) plutôt
  // que de l'empiler.
  std::optional<RequestId> pending_request;

  // LA DERNIÈRE URL ANALYSÉE AVEC SUCCÈS, servant de BASE à la PROCHAINE
  // résolution -- ce qui fait de `parse_url(entrée, base)` une résolution
  // relative réelle, pas un simple passe-plat vers `nullptr`.
  std::optional<Url> current_url;

  // L'HISTORIQUE PAR ONGLET (tâche 11). Alimenté par `Navigate` et par
  // l'activation d'un `<a href>` -- jamais par `HistoryBack`/
  // `HistoryForward` eux-mêmes, qui se contentent de dépiler l'un et
  // d'empiler l'autre. Une pile vide est IGNORÉE (§13) : le bouton reste
  // dessiné, l'App n'a aucun état grisé au J2.
  std::vector<Url> back;
  std::vector<Url> forward;

  // LE FRAGMENT ARMÉ, PAS ENCORE APPLIQUÉ (tâche 11). Posé par
  // `apply_response()` dès qu'une navigation vise une URL à fragment ;
  // consommé par `RendererCore::run()` juste après la mise en page, et
  // SEULEMENT sur `Halt::Done` -- la correspondance décalage -> rangée
  // n'existe pas encore sur une liste d'affichage partielle.
  std::optional<std::string> pending_fragment;

  // LE CRÉDIT : au plus UNE grille non acquittée par onglet. La première est
  // gratuite -- sans quoi rien ne démarrerait jamais.
  bool credit = true;
  // La dernière grille composée et pas encore émise. SUPERSÉDÉE, JAMAIS
  // PERDUE : un `optional` et non une file, parce qu'une file de grilles
  // complètes serait une file de repeints périmés.
  std::optional<Grid> pending;
  // LE NUMÉRO DE LA DERNIÈRE GRILLE ÉMISE : c'est lui, et LUI SEUL, qu'un
  // Credit doit citer pour rendre le crédit. Un Credit pour toute autre
  // séquence -- passée ou future -- ne débloque rien (voir la branche
  // Credit de RendererCore::run()).
  uint32_t last_sent = 0;

  // LE DERNIER Status ÉMIS. Status voyage HORS du crédit de Grid (ronde de
  // correction 1, T4-R2) : `in_seq` est le seul signal de « le moteur
  // travaille encore » (tâche 11), et le lier au crédit d'une grille le
  // gèlerait pendant qu'il sert le plus -- l'utilisateur tape, rien ne
  // s'affiche encore faute de crédit, et la bande d'attente devrait
  // pourtant voir l'écho bouger. `optional`, pas un simple drapeau : c'est
  // la valeur elle-même qu'on compare pour n'émettre QUE sur changement
  // (voir `same_status()` dans renderer.cpp), jamais à chaque `feed()`.
  std::optional<Status> last_status;
};

// LE MOTEUR. PRESQUE PUR : ni horloge, ni processus, et son ÉTAT (`tabs_`,
// `inbox_`) ne se pilote qu'en octets ou en messages depuis un test -- une
// machine à états qui se rejoue depuis une seule graine, comme vt::Screen.
// La SEULE exception, volontaire, est `pump()` : elle seule touche un
// descripteur réel, et seulement parce que c'est SA raison d'être (lire le
// même tuyau que `feed()`, sans bloquer, PENDANT qu'une mise en page ou un
// chargement tournent déjà). Un test qui n'appelle jamais `pump()` --
// c'est-à-dire qui n'installe pas d'`Interrupt` dont la Source la
// mentionne -- ne voit jamais cette exception : `feed()` reste octet par
// octet, déterministe, sans fd.
//
// DEUX PHASES, DÉLIBÉRÉMENT SÉPARÉES (voir le commentaire de `pump()`) :
// décoder des octets en messages est une chose, TRAITER ces messages
// (qui peut bloquer longtemps -- une mise en page, une lecture de fichier)
// en est une autre. `feed()` fait encore les deux à la suite, par
// commodité et pour ne rien casser des dizaines de cas déjà écrits contre
// elle -- mais `pump()`, elle, ne fait QUE la première : un message lu
// PENDANT un traitement long ne doit jamais être traité AVANT que ce
// traitement ne rende la main.
class RendererCore {
 public:
  // Avale les octets venus du démon, rend ceux à lui renvoyer. Décode dans
  // `inbox_` puis traite entièrement ce qui s'y trouve (voir le
  // commentaire de classe) -- ce qui inclut tout message que `pump()`
  // aurait ajouté PENDANT ce traitement même, mais seulement APRÈS le
  // message en cours d'exécution, jamais pendant.
  [[nodiscard]] std::string feed(std::string_view bytes);

  // LA POMPE D'INTERRUPTION (tâche 9 bis). Lecture NON BLOQUANTE sur `fd`
  // (le même descripteur que celui dont `feed()` reçoit déjà les octets,
  // lu ici depuis l'INTÉRIEUR d'une boucle longue via la Source injectée
  // dans `Interrupt` -- voir run_renderer() dans renderer.cpp) : les
  // messages décodés rejoignent `inbox_`, EXACTEMENT COMME `feed()`, mais
  // ne sont JAMAIS traités ici. Rend vrai si un `Stop` figure parmi eux --
  // c'est ce qui permet à `Interrupt::poll()` d'arrêter la boucle longue en
  // cours SANS attendre que `inbox_` soit vidée. [[nodiscard]] : un arrêt
  // détecté et ignoré serait un moteur qui n'arrête jamais rien.
  [[nodiscard]] bool pump(int fd);

  // BRANCHE LA COUTURE D'INTERRUPTION (tâche 9 bis). Sans appel, le moteur
  // utilise une Interrupt interne SANS source -- elle ne s'arrête jamais,
  // et c'est le bon défaut pour tous les tests qui ne testent pas `Stop`
  // lui-même (voir Interrupt::Interrupt()). `in` doit survivre au moins
  // aussi longtemps que ce `RendererCore` : run_renderer() les construit
  // tous deux sur la même pile, dans cet ordre.
  void set_interrupt(Interrupt& in) { interrupt_ = &in; }

  // Le démon nous parle un protocole que nous ne connaissons pas. Définitif.
  [[nodiscard]] bool failed() const { return dec_.failed(); }

  const std::map<TabId, TabState>& tabs_for_tests() const { return tabs_; }

 private:
  // TRAITE ENTIÈREMENT `inbox_` et rend les octets à renvoyer au démon --
  // la vraie boucle du moteur : Navigate -> parse_url -> Loader::start,
  // Loader::poll -> Response -> Page::layout, puis compose()/paint() pour
  // chaque onglet. PRIVÉE : rien, en dehors de `feed()`, n'a besoin de
  // l'appeler -- `pump()` ne le fait justement PAS, et c'est tout le
  // point.
  [[nodiscard]] std::string run();

  // L'ARRÊT EST-IL DÉFINITIF ? `pump()` rend `true` pour TROIS raisons, et
  // elles ne se ressemblent pas :
  //   - un `Stop` décodé : il a AUSSI été empilé dans `inbox_`, le sommet de
  //     `run()` le dépile, `interrupt_->reset()` le solde, et la seconde
  //     tentative va au bout. C'est une REPRISE ;
  //   - le pair a fermé (`recv` rend 0) : `recv` rendra 0 POUR TOUJOURS ;
  //   - protocole félon : `FrameReader::failed_` n'est jamais remis à faux
  //     (common/framing.cpp:11).
  // Sur les deux dernières, redemander une passe de mise en page est un ROND
  // et pas une reprise : `run()` ne rend plus jamais la main.
  //
  // ⚠️ MESURÉ, PAS DÉDUIT. Sans ce garde,
  // web_renderer_the_engine_socket_closing_during_a_long_layout_aborts_it_too
  // dépasse son délai et le superviseur du harnais le tue, et
  // web_renderer_a_felon_message_during_a_long_layout_aborts_it_too échoue.
  // La trace de terminaison du §5.3 de la spec ne vaut que pour un `Stop` ;
  // elle est complétée ici, pas contredite.
  [[nodiscard]] bool arret_definitif() const { return pair_ferme_ || dec_.failed(); }

  ToEngineDecoder dec_;
  std::map<TabId, TabState> tabs_;
  std::deque<ToEngine> inbox_;

  // ⚠️ PARTAGÉ PAR TOUS LES ONGLETS, PAS UN PAR ONGLET -- SIMPLIFICATION
  // DÉLIBÉRÉE DU J1, À REVISITER AU J7 (onglets multiples, kMaxRenderers =
  // 8). `apply_response()` route chaque `Response` vers le bon `TabState`
  // par `RequestId` (voir son commentaire dans renderer.cpp), donc UN
  // `Loader` unique reste correct pour le CONTENU -- mais une requête
  // lancée par l'onglet A et une lancée par l'onglet B partagent la même
  // file FIFO, donc le même ORDRE de service : l'onglet B attend que
  // l'onglet A soit servi, même si rien ne les lie. Inoffensif tant que
  // `WebApp` n'ouvre qu'un seul onglet (`kTab = 0` codé en dur dans
  // apps/browser/browser.cpp) ; un piège pour qui câble le multi-onglets
  // sans y repenser.
  Loader loader_;

  // L'INTERRUPT PAR DÉFAUT : sans source, elle ne s'arrête jamais (voir
  // Interrupt::Interrupt()). `interrupt_` y pointe tant que
  // `set_interrupt()` n'a pas été appelée, pour que `run()` ait TOUJOURS
  // une Interrupt valide à passer à `layout()`/`Loader::poll()`, y compris
  // dans les dizaines de tests qui ne testent pas `Stop`.
  Interrupt default_interrupt_;

  // ⚠️ PARTAGÉE PAR TOUS LES ONGLETS ELLE AUSSI, MÊME SIMPLIFICATION DU J1
  // QUE `loader_` CI-DESSUS, EN PLUS SÉRIEUX : la branche `Stop` de
  // `run()` (`[&](const Stop&) { interrupt_->request_stop(); }`) NE
  // REGARDE JAMAIS `m.tab` -- un `Stop` sur N'IMPORTE QUEL onglet arrête
  // la mise en page ou le chargement EN COURS de TOUS les onglets, pas
  // seulement du sien. De même, `interrupt_->reset()` dans la branche
  // `Navigate` remet à zéro le drapeau PARTAGÉ, quel que soit l'onglet qui
  // navigue. Sans conséquence tant qu'un seul onglet existe réellement
  // (`kTab = 0`) ; à corriger avant le J7 en donnant à chaque `TabState`
  // sa PROPRE `Interrupt`.
  Interrupt* interrupt_ = &default_interrupt_;

  // LE PAIR A FERMÉ SON BOUT DU TUBE. Posé par `pump()` sur un `recv()` à
  // zéro, jamais remis à faux : c'est le sens même du mot. Lu par
  // arret_definitif() seulement.
  bool pair_ferme_ = false;
};

}  // namespace sshos::web
