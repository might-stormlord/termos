#pragma once

#include <sys/resource.h>
#include <sys/types.h>

#include <string>
#include <vector>

#include "common/fd.hpp"

namespace sshos {

// LE DESCRIPTEUR SUR LEQUEL LE MOTEUR TROUVE SON TUYAU. Une constante
// PARTAGEE : les deux bouts doivent s'accorder, et le moteur ne reçoit
// aucun argument pour le lui dire -- il lit fd 3, point final. Exposée ici
// (plutôt que gardée locale à spawn.cpp) pour que `main.cpp`, qui pose ce
// même numéro dans `run_renderer(3)`, n'ait plus à le retenir séparément :
// deux littéraux qui doivent rester égaux sans rien qui les relie sont
// exactement le genre de couplage silencieux que ce projet a déjà payé.
inline constexpr int kEngineSocketFd = 3;

// LE PLAFOND RLIMIT_FSIZE DU MOTEUR (voir spawn.cpp pour l'historique du
// correctif de la tâche 5 : `RLIMIT_FSIZE = 0` livrait SIGXFSZ dès le
// premier `write()` du journal du moteur). Exposée ici, plutôt que gardée
// locale à spawn.cpp, pour la MÊME raison que `kEngineSocketFd` ci-dessus :
// cette valeur doit rester au-dessus de `kJournalMaxBytes`
// (`daemon/journal.hpp`), et un test (`tests/test_browser_spawn.cpp`,
// `browser_spawn_engine_file_size_ceiling_stays_above_the_journal_cap`)
// vérifie mécaniquement ce rapport plutôt que de le laisser au seul
// commentaire -- exactement le motif que `proto.hpp` met en garde contre
// pour `kHeaderSize` : deux copies entretenues à la main auraient pu
// diverger sans qu'aucun avertissement du compilateur ne le signale.
inline constexpr rlim_t kEngineMaxFileSize = 256ull * 1024;  // 256 Kio

// LE MOTEUR, SON PROCESSUS, ET NOTRE BOUT DU TUYAU.
struct EngineProc {
  pid_t pid = -1;
  Fd sock;              // notre extrémité du socketpair
  std::string error;    // vide si tout va bien

  // PAS DE `pid > 0` ICI. Un lanceur de test rend un socketpair sans aucun
  // processus derrière -- ce qui est parfaitement utilisable -- et c'est le
  // pid, pas l'état général, qu'on teste avant d'appeler watch_child().
  [[nodiscard]] bool ok() const { return error.empty() && sock.valid(); }
};

// LANCE `exe` AVEC `args`, DANS SON PROPRE PROCESSUS ET SA PROPRE SESSION.
//
// PATRON : launch_updater (src/daemon/session.cpp), un fork() SIMPLE.
// ⚠️ JAMAIS spawn_detached : son double fork rend le pid de l'INTERMÉDIAIRE,
// qui meurt en quelques millisecondes ; le vrai travail, reparenté à init, ne
// pourrait plus jamais être récolté par le waitpid(-1) de reap_children --
// et Host::watch_child surveillerait un fantôme.
//
// `args` a une valeur par défaut de PRODUCTION, et c'est délibérément ce
// sens-là : le chemin réel est le défaut, la variation n'existe que pour les
// tests. C'est le patron de GoldenPlatform, à l'envers de la couture
// dangereuse que le §15.6 de la spec met en garde.
//
// Rend un EngineProc dont `error` est vide en cas de succès. UN EXECVE RATÉ
// EST RAPPORTÉ : l'enfant écrit son errno dans un tube CLOEXEC qu'un exec
// réussi referme tout seul. Sans ce tube, un exec raté ne se découvre que par
// une fenêtre qui reste vide -- le fork a réussi, le socketpair existe, et
// personne n'écrit jamais dedans.
[[nodiscard]] EngineProc spawn_engine(const std::string& exe,
                                      std::vector<std::string> args = {"--web-renderer"});

// LE BINAIRE À LANCER COMME MOTEUR : L'INODE DE CE PROCESSUS, JAMAIS LE
// CHEMIN INSTALLÉ.
//
// C'EST L'INVERSE EXACT DE `daemon_exe_path()` (daemon/daemonize.hpp), ET
// C'EST VOULU (revue finale du jalon 1, I1 de la tranche 3). Là-bas, le
// client veut relancer le démon NEUF après une mise à jour : le chemin est
// la bonne réponse. Ici, le moteur n'est pas un successeur, c'est un
// JUMEAU -- il parle au démon un protocole binaire privé (`web/wire/`) qui,
// contrairement à `common/proto.*`, n'a NI Hello, NI Welcome, NI
// Incompatible : aucune négociation de version, donc aucune tolérance à
// l'écart d'âge.
//
// Or ce démon est fait pour SURVIVRE aux mises à jour : `update:apply`
// remplace le binaire installé pendant qu'il tourne, et le redémarrage est
// un geste séparé de l'utilisateur, qui peut attendre des jours sur un
// bureau détaché. Par le CHEMIN, une fenêtre Navigateur ouverte après la
// mise à jour lançait donc la version B comme moteur d'un démon version A.
// Au mieux : `dec_.failed()` -> SIGKILL -> « le moteur a envoye n'importe
// quoi », un diagnostic qui n'a rien à voir avec la vérité (« votre bureau
// est plus vieux que votre binaire »), et le budget de relance qui
// s'épuise. Au pire, si la numérotation des tags a survécu mais qu'un champ
// a changé : une trame mal interprétée EN SILENCE.
//
// Par l'INODE, les deux processus sont toujours la même image, et la
// question de version ne se pose plus du tout -- c'est pourquoi
// `kWireVersion`, définie et jamais lue, a été retirée plutôt que câblée.
//
// EFFET DE BORD VOULU : `src/app/catalog.cpp` n'a plus besoin d'inclure
// `daemon/daemonize.hpp`, donc la seule entorse de couches délibérée du
// jalon disparaît avec.
[[nodiscard]] std::string engine_exe_path();

}  // namespace sshos
