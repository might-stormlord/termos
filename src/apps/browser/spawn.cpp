#include "apps/browser/spawn.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "common/errmsg.hpp"
#include "common/oom.hpp"

namespace sshos {
namespace {

// kEngineSocketFd vit désormais dans spawn.hpp, partagée avec main.cpp
// (voir son commentaire là-bas).

// Plafonds du bac à sable. Généreux : ils ne sont pas là pour régler la
// consommation d'un moteur normal, mais pour borner ce qu'un moteur COMPROMIS
// peut faire avant de mourir.
constexpr rlim_t kMaxAddressSpace = 2ull * 1024 * 1024 * 1024;  // 2 Gio

// PAS ZÉRO, DEPUIS LA TÂCHE 5 -- ET C'EST UN CORRECTIF, PAS UNE RÉGRESSION.
// `RLIMIT_FSIZE = 0` datait de la tâche 2, quand « il n'écrit rien » était
// vrai à la lettre : aucun code de ce projet ne demandait encore au moteur
// d'écrire un octet sur disque. Depuis que web/renderer/renderer.cpp ouvre
// SON PROPRE Journal (§7 de la spec, tâche 5), ce n'est plus vrai -- et la
// première ligne de ce journal, « demarrage pid=... », est un `write()` sur
// un fichier régulier. Mesuré EN VRAI sur ce dépôt le 22 août 2026 : avec
// `RLIMIT_FSIZE = 0`, ce `write()` dépasse la limite dès son premier octet,
// le noyau lève SIGXFSZ, dont la disposition PAR DÉFAUT est de TERMINER le
// processus -- le moteur mourait donc à CHAQUE démarrage, avant même
// d'avoir eu la chance d'écrire quoi que ce soit (le fichier restait
// littéralement vide). Ni un plantage ni un protocole félon : une sonde
// bout-en-bout (tools/verif_moteur_meurt.py) l'a vu directement, un test
// unitaire seul ne pouvait pas -- FauxMoteur ne lance jamais de vrai
// processus.
//
// `daemon/journal.hpp` borne lui-même sa taille à `kJournalMaxBytes`
// (64 Kio, remis à zéro au-delà) : cette limite-ci doit rester
// CONFORTABLEMENT au-dessus, pour couvrir le dépassement d'une ligne avant
// que Journal ne se retronque lui-même -- pas couplée par le code (ce
// fichier ne connaît pas daemon/, et ne doit pas apprendre à le connaître
// juste pour un entier), mais par ce commentaire : si `kJournalMaxBytes`
// grossit un jour, cette valeur doit grossir avec elle.
constexpr rlim_t kMaxFileSize = 256ull * 1024;                  // 256 Kio, borné, pas nul
constexpr rlim_t kMaxCore = 0;

void borner(int quoi, rlim_t valeur) {
  struct rlimit lim {};
  lim.rlim_cur = valeur;
  lim.rlim_max = valeur;
  ::setrlimit(quoi, &lim);
}

}  // namespace

EngineProc spawn_engine(const std::string& exe, std::vector<std::string> args) {
  EngineProc out;

  int sv[2] = {-1, -1};
  if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) {
    out.error = "socketpair a echoue : " + strerror_fr(errno);
    return out;
  }

  // LE TUYAU DE RAPPORT : l'enfant y écrit son errno si execve échoue, et un
  // exec REUSSI le referme tout seul, puisqu'il est CLOEXEC. Motif déjà écrit
  // et éprouvé dans Pty::spawn.
  int report[2] = {-1, -1};
  if (::pipe2(report, O_CLOEXEC) != 0) {
    const std::string e = strerror_fr(errno);
    ::close(sv[0]);
    ::close(sv[1]);
    out.error = "pipe2 a echoue : " + e;
    return out;
  }

  // Les argv sont construits AVANT le fork : entre fork et execve, allouer
  // est interdit.
  std::vector<char*> raw;
  raw.reserve(args.size() + 2);
  raw.push_back(const_cast<char*>(exe.c_str()));
  for (std::string& a : args) raw.push_back(const_cast<char*>(a.c_str()));
  raw.push_back(nullptr);

  const pid_t pid = ::fork();
  if (pid < 0) {
    const std::string e = strerror_fr(errno);
    ::close(sv[0]); ::close(sv[1]);
    ::close(report[0]); ::close(report[1]);
    out.error = "fork a echoue : " + e;
    return out;
  }

  if (pid == 0) {
    // ---- ENFANT. Uniquement des fonctions sûres vis-à-vis des signaux. ----

    // 1. LE MASQUE SURVIT À EXECVE, et le démon bloque SIGTERM/INT/CHLD pour
    //    son signalfd. Sans ce rétablissement, le moteur hériterait de
    //    SIGCHLD bloqué et accumulerait ses propres zombies.
    sigset_t vide;
    sigemptyset(&vide);
    ::sigprocmask(SIG_SETMASK, &vide, nullptr);

    // 2. UNE DISPOSITION SIG_IGN EST HÉRITÉE À TRAVERS EXECVE (sonde du
    //    projet : SigIgn: 0000000000000001 avec, 0 sans).
    struct sigaction dfl {};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    const int signaux[] = {SIGPIPE, SIGHUP, SIGTERM, SIGINT, SIGCHLD};
    for (int sig : signaux) ::sigaction(sig, &dfl, nullptr);

    // 3. QUAND LA MÉMOIRE MANQUE, C'EST LUI QUI TOMBE. Le -1000 du démon
    //    s'hérite ; sacrifice_to_oom() écrit une valeur ABSOLUE et subsume
    //    donc le drop.
    sacrifice_to_oom();

    // 4. SA PROPRE SESSION : pour qu'un SIGKILL au groupe atteigne tout ce
    //    que le moteur a pu engendrer, et rien d'autre.
    ::setsid();

    // 5. LE BAC À SABLE. NPROC = 0 : un moteur compromis ne doit pouvoir
    //    engendrer NI un shell, NI un second moteur.
    borner(RLIMIT_AS, kMaxAddressSpace);
    borner(RLIMIT_NPROC, 0);
    borner(RLIMIT_FSIZE, kMaxFileSize);
    borner(RLIMIT_CORE, kMaxCore);
    ::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);

    // 6. dup2 EFFACE FD_CLOEXEC, ET C'EST EXACTEMENT L'EFFET VOULU : tout le
    //    reste des descripteurs du démon naît CLOEXEC et disparaît seul à
    //    l'execve. Celui-ci est le seul qui doit traverser.
    //
    // FERMER sv[0] EN PREMIER, ET C'EST DÉLIBÉRÉ : sv[0] est le bout du
    // PARENT, l'enfant n'en a jamais besoin, donc rien n'oblige à attendre.
    // Le faire APRÈS le dup2 ci-dessous serait un bogue à retardement : si
    // sv[0] valait déjà kEngineSocketFd (3) -- ce qui arrive dès que ce
    // descripteur est le premier libre, donc à peu près à chaque premier
    // appel d'un processus frais, mesuré ici même avec strace -- alors
    // `dup2(sv[1], 3)` fermerait sv[0] tout seul en réutilisant son numéro,
    // et le `close(sv[0])` qui suivrait fermerait alors le tuyau flambant
    // neuf au lieu de ne rien faire. Un enfant qui exécute malgré tout (le
    // fork et l'exec réussissent) mais sans plus rien sur le descripteur 3
    // -- exactement le symptôme observé : `dash: 3: Bad file descriptor`.
    ::close(sv[0]);
    if (sv[1] != kEngineSocketFd) {
      ::dup2(sv[1], kEngineSocketFd);
      ::close(sv[1]);
    } else {
      // Déjà au bon numéro : il ne reste qu'à lui retirer son CLOEXEC, que
      // SOCK_CLOEXEC lui a posé à la création.
      ::fcntl(kEngineSocketFd, F_SETFD, 0);
    }

    // 7. Ni entrée, ni sortie, ni erreur : le moteur ne parle que par son
    //    tuyau et par son propre journal.
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      ::dup2(devnull, 0);
      ::dup2(devnull, 1);
      ::dup2(devnull, 2);
      if (devnull > 2) ::close(devnull);
    }

    ::execv(raw[0], raw.data());

    const int e = errno;
    const ssize_t ignore = ::write(report[1], &e, sizeof e);
    (void)ignore;
    ::_exit(127);
  }

  // ---- PARENT ----
  ::close(sv[1]);
  ::close(report[1]);

  int child_errno = 0;
  ssize_t got = 0;
  while ((got = ::read(report[0], &child_errno, sizeof child_errno)) < 0 &&
         errno == EINTR) {
  }
  ::close(report[0]);

  if (got == static_cast<ssize_t>(sizeof child_errno)) {
    // L'exec a échoué. L'enfant est déjà mort ou sur le point de l'être : on
    // le récolte ICI plutôt que de le confier à Host::watch_child, qui
    // attendrait un moteur qui n'a jamais existé.
    ::close(sv[0]);
    int st = 0;
    while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
    out.error = "impossible de lancer « " + exe + " » : " + strerror_fr(child_errno);
    return out;
  }

  out.pid = pid;
  out.sock.reset(sv[0]);
  return out;
}

}  // namespace sshos
