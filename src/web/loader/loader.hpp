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
  // qu'un « Stop » aboutisse en moins de 100 ms. Pire intervalle entre deux
  // consultations d'Interrupt pendant `layout()`, min-of-max sur trois
  // passes, quatre formes de document (lignes courtes, un seul mot, mots de
  // 1023 octets, un mot par ligne de 1 Mio) :
  //     8 Mio  ->  2,4 à 32,6 ms     <- sous le budget, avec de la marge
  //    16 Mio  ->  9,5 à 78,8 ms     <- sous le budget, sans marge
  //    32 Mio  ->  3,1 à 230,0 ms    <- BUDGET FRANCHI
  // 8 Mio est donc la plus grande borne qui tienne le §14.3 sur TOUTES les
  // formes. Le jour où `layout()` cédera la main pendant la croissance de
  // `rows_` et pendant la construction du vecteur de glyphes d'une ligne
  // logique -- les deux seuls tronçons qui dominent encore ces chiffres --
  // cette borne pourra remonter, et c'est la mesure qui le dira.
  static constexpr size_t kMaxFileBytes = 8u * 1024u * 1024u;

 private:
  struct Pending {
    RequestId id = 0;
    Request request;
  };

  std::vector<Pending> pending_;
  RequestId next_id_ = 1;
};

}  // namespace sshos::web
