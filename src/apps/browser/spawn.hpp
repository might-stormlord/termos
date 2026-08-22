#pragma once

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

}  // namespace sshos
