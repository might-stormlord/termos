#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "web/engine/interrupt.hpp"
#include "web/url/url.hpp"

namespace sshos::web {

using RequestId = uint64_t;

// Ce que le moteur demande : une URL DÉJÀ analysée (voir web/url), jamais
// une chaîne brute. Analyser une chaîne tapée par l'utilisateur est le
// travail de l'APPELANT -- la tâche 9 bis, où Navigate{chaîne} ->
// parse_url() -> Loader::start(Request) -- et ce n'est délibérément pas
// celui de Loader : le parsing appartient là où la chaîne arrive.
struct Request {
  Url url;
};

// Ce que le moteur reçoit en retour. error EST NOMMÉE quand !ok : jamais
// un silence -- c'est tout l'objet de l'aiguillage de schéma ci-dessous.
struct Response {
  RequestId id = 0;
  bool ok = false;
  std::string mime;      // « text/plain », « text/html »...
  std::string charset;
  std::string body;
  std::string error;     // rempli si !ok, et NOMME la raison
};

// ASYNCHRONE DANS SA FORME, SYNCHRONE DANS SON CORPS -- DÉLIBÉRÉMENT (§14.3
// de la spec). Une page a trente sous-ressources ; un fetch() bloquant qui
// rendrait un corps obligerait à reprendre toute la boucle du moteur le
// jour où elles arrivent en parallèle. Coût AUJOURD'HUI : zéro -- start()
// se contente de mettre une requête en file, et poll() en traite une,
// entièrement, avant de rendre la main. Coût PLUS TARD, si cette forme
// n'existait pas : la réécriture de la boucle du moteur.
//
// L'AIGUILLAGE, PAS L'IMPLÉMENTATION, VIENT EN PREMIER (§14.1) : file: et
// data: sont reconnus et servis ; TOUT AUTRE SCHÉMA REND UNE ERREUR NOMMÉE
// (« schéma non supporté : https »), jamais un silence. Le jour où web/http
// arrive, brancher son schéma est LE CHANGEMENT D'UNE LIGNE dans le
// switch de loader.cpp -- et ce changement d'une ligne EST la preuve de
// l'appelant : un aiguillage qu'on ne change jamais est un aiguillage dont
// personne n'a eu besoin.
class Loader {
 public:
  // Met une requête en file d'attente et rend son identifiant tout de
  // suite. N'ACCOMPLIT AUCUNE ENTRÉE-SORTIE elle-même : c'est poll() qui
  // traite la requête, au moment où le moteur peut se permettre d'attendre.
  //
  // APPELANT DE PRODUCTION (tâche 9 bis) : la branche `Navigate` de
  // `RendererCore::run()`, qui démarre un chargement dès qu'une navigation
  // analysée avec succès existe.
  //
  // ⚠️ ET `tools/balayage.py` NE SIGNALE PAS celle-ci -- même angle mort
  // que cancel() ci-dessous : `FileJob::start()`
  // (src/apps/files/job.cpp, appelé depuis src/apps/files/files.cpp:801,
  // 870, 1201) porte le même nom NU et a, lui, des appelants de
  // production. Le nom `start` ressort donc avec src>0 dans le balayage.
  [[nodiscard]] RequestId start(Request r);

  // Traite la PROCHAINE requête en attente, ENTIÈREMENT, et en rend la
  // réponse -- ou nullopt si aucune requête n'attend. INTERRUPTIBLE : une
  // lecture en cours consulte `in` et s'arrête dès qu'un arrêt a été
  // demandé, plutôt que de vider un fichier énorme jusqu'au bout.
  //
  // APPELANT DE PRODUCTION (tâche 9 bis) : `RendererCore::run()` l'appelle
  // en boucle à chaque tour, après avoir traité `inbox_`, pour récupérer
  // toutes les réponses prêtes.
  //
  // ⚠️ ET `tools/balayage.py` NE SIGNALE PAS celle-ci NON PLUS -- encore le
  // même angle mort : `Interrupt::poll()` (web/engine/interrupt.hpp), APPELÉ
  // pour de vrai depuis PlainTextPage::layout (tâche 7) et depuis
  // load_file() (tâche 9, loader.cpp), porte le même nom nu et a, lui, un
  // appelant de production. Le nom `poll` ressort donc avec src>0.
  [[nodiscard]] std::optional<Response> poll(Interrupt& in);

  // Retire une requête de la file d'attente si elle n'a pas encore été
  // traitée : poll() ne la verra jamais, comme si elle n'avait jamais été
  // demandée. Sans effet si `id` est déjà traitée ou inconnue.
  //
  // APPELANT DE PRODUCTION (tâche 9 bis) : la branche `Navigate` de
  // `RendererCore::run()`, quand un second `Navigate` arrive sur un onglet
  // dont le chargement précédent n'est pas encore servi.
  //
  // ⚠️ ET `tools/balayage.py` NE SIGNALE PAS celle-ci -- même angle mort
  // que celui documenté pour Page::layout() dans web/engine/page.hpp :
  // l'outil indexe par nom NU, sans portée, et `FileJob::cancel()`
  // (src/apps/files/job.cpp) a, lui, des appelants de production
  // (src/apps/files/job.cpp:28, src/apps/files/files.cpp:774 et 840). Le
  // nom `cancel` ressort donc avec src>0 dans le balayage et ne devient
  // jamais candidat, quel que soit l'état réel de CETTE méthode-ci. Vérifié
  // à la tâche 9 : ne pas lire son absence de la liste des candidats comme
  // une preuve qu'elle a un appelant.
  void cancel(RequestId id);

  // La borne au-delà de laquelle une URL data: est refusée SANS ÊTRE
  // DÉCODÉE -- avant même de savoir si son corps est du base64 ou du texte
  // percent-encodé. Publique pour que les tests construisent une charge
  // exactement à la limite, plutôt que de recopier la valeur.
  static constexpr size_t kMaxDataUrlBytes = 2u * 1024u * 1024u;

  // LA BORNE DE `file:`, SYMÉTRIQUE DE CELLE DE `data:` (revue finale du
  // jalon 1, I3 de la tranche 2). Elle n'existait pas : `load_file()`
  // appelait `body.append()` jusqu'à EOF, sans borne, alors que le `fstat`
  // était déjà fait et que `st_size` était lu puis JETÉ. Deux conséquences
  // mesurées :
  //   - `file:///dev/zero` passe le contrôle S_ISDIR (c'est un S_ISCHR) et
  //     ne finit JAMAIS : sous le RLIMIT_AS de 2 Gio du bac à sable, le
  //     moteur mourait par SIGABRT (std::bad_alloc non rattrapée), sans
  //     qu'aucun message ne nomme la raison -- alors que NOMMER LA RAISON
  //     est le principe explicite de ce module ;
  //   - la mise en page amplifie de 2x à 15,5x, donc un fichier local de
  //     ~130 Mio suffisait à franchir ce même RLIMIT_AS.
  //
  // ⚠️ LA VALEUR EST CHOISIE PAR LA MESURE, PAS PAR LE GOÛT. Le §14.3 exige
  // qu'un « Stop » aboutisse en moins de 100 ms.
  //
  // MÉTHODE, ET ELLE COMPTE : pire intervalle entre deux consultations
  // d'`Interrupt` pendant `layout()`, sur quatre formes de document, à
  // `cols = 80` -- **DIX PASSES, MINIMUM ET MAXIMUM rapportés séparément
  // pour chaque forme**. Le premier relevé de ce dossier prenait un
  // « min-of-max sur trois passes » : trop peu de passes pour que le minimum
  // soit stable, et un chiffre unique qui cachait l'étendue. Il avait ainsi
  // gravé « 230,0 ms à 32 Mio » comme un fait mesuré alors que c'était du
  // bruit, et déclaré 16 Mio « sous le budget » alors que dix passes le
  // montrent FRANCHI. Un budget se juge sur le MAXIMUM, jamais sur un
  // minimum ; corrigé à la revue finale (N3).
  //
  //                            8 Mio          16 Mio          32 Mio
  //   lignes de 79 octets    5,6- 11,3 ms   11,6- 17,2 ms   23,0- 49,4 ms
  //   un seul mot, aucun \n  31,7- 74,9 ms   66,0-116,1 ms  126,6-155,0 ms
  //   mots de 1023 octets    33,5- 60,7 ms   64,1-148,7 ms  124,5-285,4 ms
  //   un mot par ligne 1 Mio  2,3-  7,2 ms   12,2- 20,4 ms    2,9-  4,5 ms
  //   ------------------------------------------------------------------
  //   pire, toutes formes         74,9 ms        148,7 ms        285,4 ms
  //                          SOUS LE BUDGET    FRANCHI         FRANCHI
  //
  // 8 Mio est donc la plus grande borne de cette échelle qui tienne le §14.3
  // sur TOUTES les formes, avec une marge d'environ 1,3x au pire observé. Le
  // jour où `layout()` cédera la main pendant la croissance de `rows_` et
  // pendant la construction du vecteur de glyphes d'une ligne logique -- les
  // deux seuls tronçons qui dominent encore ces chiffres, et qu'aucun `poll()`
  // ne peut couper -- cette borne pourra remonter, et c'est la mesure qui le
  // dira.
  static constexpr size_t kMaxFileBytes = 8u * 1024u * 1024u;

  // ⚠️ LA MARGE CI-DESSUS DÉPEND DE LA LARGEUR DU VIEWPORT, ET RIEN NE LE
  // DISAIT. C'est le vrai danger de la constante précédente : deux valeurs de
  // COUCHES DIFFÉRENTES tiennent ensemble un budget du §14.3, et aucune des
  // deux ne nommait l'autre. Plus le viewport est étroit, plus `layout()`
  // produit de rangées pour le même document -- et c'est la croissance de
  // `rows_` qui domine le pire intervalle. Mesuré à 8 Mio, dix passes :
  //
  //     cols=5    109,1 à 254,8 ms   <- BUDGET FRANCHI sur les QUATRE formes
  //     cols=10    43,2 à 126,9 ms   <- BUDGET FRANCHI sur deux formes
  //     cols=20     3,2 à  68,3 ms   <- tient, sans marge
  //     cols=24     2,9 à  40,8 ms   <- tient
  //     cols=80     0,7 à  74,9 ms   <- tient
  //
  // (Même méthode : dix passes, quatre formes, minimum et maximum.)
  //
  // LA GARANTIE VIENT DU NAVIGATEUR, PAS D'ICI : `WebApp::min_size()`
  // (`apps/browser/browser.hpp`) rend `{24, 6}`, `wm/window.cpp`
  // (`frame_min`/`clamp_to`) refuse de descendre une fenêtre sous son
  // minimum, et `content_rect()` garde TOUTE la largeur cliente. Le moteur ne
  // peut donc jamais recevoir moins de 24 colonnes.
  //
  // CE COUPLAGE EST TENU PAR UN CAS, PAS PAR CE COMMENTAIRE :
  // `browser_min_size_keeps_the_viewport_above_the_layout_budget_floor`
  // (tests/test_browser.cpp) échoue si le plancher du navigateur descend sous
  // cette valeur. Abaisser `min_size()` sans revenir ici casserait le §14.3
  // en silence -- exactement ce que ce projet a déjà payé avec deux
  // constantes de protocole entretenues à la main.
  static constexpr uint16_t kMinLayoutCols = 24;

 private:
  struct Pending {
    RequestId id = 0;
    Request request;
  };

  std::vector<Pending> pending_;
  RequestId next_id_ = 1;
};

}  // namespace sshos::web
