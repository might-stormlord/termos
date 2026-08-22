#include "apps/browser/spawn.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <string>

#include <sys/stat.h>

#include <cstdlib>

#include "daemon/daemonize.hpp"
#include "daemon/journal.hpp"
#include "harness.hpp"

using namespace sshos;

namespace {

// REQUIRE fait un `return;` NU : toute libération de fin de fonction est
// sautée. Un enfant non récolté devient un zombie que le waitpid(-1) de
// test_daemon.cpp ramassera, et le try_reap() qui l'attendait recevra ECHILD
// POUR TOUJOURS -- mesuré : un échec sur quatre lancements.
struct WaitGuard {
  pid_t pid;
  ~WaitGuard() {
    if (pid <= 0) return;
    int st = 0;
    while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
  }
};

// POSE UNE VARIABLE D'ENVIRONNEMENT ET LA RESTAURE, MÊME SI UN `REQUIRE`
// TOMBE ENTRE-TEMPS. `tests/main.cpp` fait tourner TOUS les cas dans un
// unique processus ouvrier : une fuite ici serait vue par tous les cas
// suivants, et la casse apparaîtrait loin du coupable.
struct EnvGuard {
  std::string nom;
  std::string avant;
  bool existait = false;

  EnvGuard(const char* n, const char* valeur) : nom(n) {
    if (const char* v = ::getenv(n)) {
      existait = true;
      avant = v;
    }
    ::setenv(n, valeur, 1);
  }
  ~EnvGuard() {
    if (existait) {
      ::setenv(nom.c_str(), avant.c_str(), 1);
    } else {
      ::unsetenv(nom.c_str());
    }
  }
  EnvGuard(const EnvGuard&) = delete;
  EnvGuard& operator=(const EnvGuard&) = delete;
};

// Lit tout ce que l'enfant écrit sur le descripteur 3, jusqu'à l'EOF.
std::string lire_tout(int fd) {
  std::string out;
  char buf[512];
  for (;;) {
    const ssize_t n = ::read(fd, buf, sizeof buf);
    if (n > 0) { out.append(buf, static_cast<size_t>(n)); continue; }
    if (n < 0 && errno == EINTR) continue;
    return out;
  }
}

// Fait dire à l'enfant une ligne de son propre /proc, par le descripteur 3.
std::string ce_que_lenfant_voit(const std::string& commande) {
  EngineProc p = spawn_engine("/bin/sh", {"-c", commande});
  if (!p.ok()) return "SPAWN: " + p.error;
  WaitGuard g{p.pid};
  return lire_tout(p.sock.get());
}

}  // namespace

TEST(browser_spawn_reports_a_failed_exec_instead_of_leaving_an_empty_window) {
  // LE TUBE D'ERRNO EXISTE POUR CE CAS-LA, ET POUR LUI SEUL. Sans lui, un
  // execve raté ne se découvre que par une fenêtre vide : le fork a réussi,
  // le socketpair existe, et personne n'écrit jamais dedans.
  EngineProc p = spawn_engine("/chemin/qui/nexiste/pas/termos");
  CHECK(!p.ok());
  CHECK(p.error.find("/chemin/qui/nexiste/pas/termos") != std::string::npos);
  CHECK(p.pid <= 0);
  CHECK(!p.sock.valid());
}

TEST(browser_spawn_hands_the_socket_to_the_child_on_descriptor_three) {
  const std::string vu = ce_que_lenfant_voit("printf pong >&3");
  CHECK_EQ(vu, std::string("pong"));
}

TEST(browser_spawn_clears_the_inherited_signal_mask) {
  // LE MASQUE SURVIT A EXECVE, et le démon bloque SIGTERM/INT/CHLD pour son
  // signalfd. Sans le rétablissement, le moteur hériterait de SIGCHLD bloqué
  // -- et un moteur qui ne peut pas récolter ses propres enfants est un
  // moteur qui accumule des zombies pour la vie du bureau.
  //
  // SURVIVANTE DE CAMPAGNE, corrigée ici : la première version de ce cas
  // passait « grep ^SigBlk /proc/self/status >&3 » à dash, et une campagne
  // de mutation a montré qu'elle passait TOUJOURS, même avec le
  // rétablissement du masque retiré du code de production. Raison mesurée
  // avec strace : dash, avant d'exec(3) une commande EXTERNE comme grep,
  // remet lui-même son propre masque à zéro (`rt_sigprocmask(SIG_SETMASK,
  // [], ...)` juste avant l'execve de grep) -- un nettoyage que dash fait
  // pour SES PROPRES enfants, sans rapport avec notre code. Le test ne
  // mesurait donc jamais notre réglage : il mesurait le nettoyage de dash.
  //
  // La commande ci-dessous ne fork aucun exécutable externe -- `while`,
  // `read`, `case`, `printf` et la redirection `<` sont des BUILTINS de
  // dash -- donc c'est bien le masque de dash LUI-MEME, celui qu'on a hérité
  // directement de spawn_engine(), qui est lu.
  sigset_t bloque;
  sigemptyset(&bloque);
  sigaddset(&bloque, SIGTERM);
  sigaddset(&bloque, SIGCHLD);
  sigset_t avant;
  REQUIRE_EQ(::sigprocmask(SIG_BLOCK, &bloque, &avant), 0);

  const std::string vu = ce_que_lenfant_voit(
      "while read -r l; do case \"$l\" in "
      "SigBlk:*) printf '%s' \"$l\" >&3;; esac; done < /proc/self/status");

  ::sigprocmask(SIG_SETMASK, &avant, nullptr);

  // SigBlk s'écrit en hexadécimal sur 16 chiffres ; « tout à zéro » est la
  // seule réponse acceptable.
  CHECK(vu.find("0000000000000000") != std::string::npos);
}

TEST(browser_spawn_resets_an_inherited_sig_ign_disposition) {
  // UNE DISPOSITION SIG_IGN SURVIT A EXECVE (contrairement au masque, qui
  // est un réglage séparé mais soumis au même risque d'héritage). Le démon
  // met SIGPIPE à SIG_IGN dans become_daemon() (src/daemon/daemonize.cpp) --
  // « un client qui meurt ne doit pas tuer le démon ». Si spawn_engine() ne
  // rétablissait pas SIG_DFL, le moteur web hériterait de ce SIG_IGN et
  // pourrait, par exemple, ne jamais mourir sur un SIGPIPE alors qu'il en
  // dépend pour détecter une extrémité fermée.
  //
  // MEME PARADE QUE LE CAS PRECEDENT : aucune commande externe, pour ne pas
  // laisser dash nettoyer la disposition à notre place avant de nous
  // répondre.
  struct sigaction ign {};
  ign.sa_handler = SIG_IGN;
  sigemptyset(&ign.sa_mask);
  struct sigaction avant {};
  REQUIRE_EQ(::sigaction(SIGPIPE, &ign, &avant), 0);

  const std::string vu = ce_que_lenfant_voit(
      "while read -r l; do case \"$l\" in "
      "SigIgn:*) printf '%s' \"$l\" >&3;; esac; done < /proc/self/status");

  ::sigaction(SIGPIPE, &avant, nullptr);

  // SigIgn code SIGPIPE (numéro 13) sur le bit 1<<12 = 0x1000. « pas ce
  // bit-là » est le test : les autres signaux gérés par ailleurs (aucun ici)
  // ne sont pas en cause.
  CHECK(vu.find("0000000000001000") == std::string::npos);
  CHECK(!vu.empty());
}

TEST(browser_spawn_puts_the_engine_in_its_own_session) {
  // setsid() : pour qu'un SIGKILL au GROUPE atteigne tout ce que le moteur a
  // pu engendrer, et rien d'autre.
  EngineProc p = spawn_engine("/bin/sh", {"-c", "printf x >&3; sleep 5"});
  REQUIRE(p.ok());
  WaitGuard g{p.pid};
  char c = 0;
  REQUIRE_EQ(::read(p.sock.get(), &c, 1), static_cast<ssize_t>(1));  // il a démarré
  CHECK_EQ(::getsid(p.pid), p.pid);
  ::kill(-p.pid, SIGKILL);   // au GROUPE : c'est ce que setsid rend possible
}

TEST(browser_spawn_makes_the_engine_the_first_to_be_sacrificed) {
  // LE DEMON EST A -1000 ET LE REGLAGE S'HERITE. Le moteur digère du HTML, du
  // TLS et du JPEG venus d'Internet : quand la mémoire manque, c'est LUI qui
  // doit tomber, pas le bureau qui porte les terminaux ouverts.
  //
  // Détail qui rassure : REMONTER un oom_score_adj ne demande aucune
  // capacité -- seule la descente exige CAP_SYS_RESOURCE. Ce réglage-ci
  // réussit donc partout, y compris dans un conteneur restreint.
  const std::string vu = ce_que_lenfant_voit("cat /proc/self/oom_score_adj >&3");
  CHECK_EQ(vu.substr(0, 3), std::string("500"));
}

TEST(browser_spawn_forbids_the_engine_from_gaining_privileges) {
  const std::string vu = ce_que_lenfant_voit("grep ^NoNewPrivs /proc/self/status >&3");
  CHECK(vu.find("1") != std::string::npos);
}

TEST(browser_spawn_sets_the_process_limit_to_zero) {
  // RLIMIT_NPROC = 0 : un moteur compromis ne doit pas pouvoir engendrer quoi
  // que ce soit -- ni un shell, ni un second moteur.
  //
  // CE CAS ASSERTE QUE LA LIMITE EST POSÉE, PAS QUE `fork()` ÉCHOUE, et la
  // distinction vient d'une MESURE faite sur cette machine le 21 août 2026 :
  //
  //     uid effectif 0, CapEff = 000001ffffffffff (CAP_SYS_RESOURCE présente)
  //     -> setrlimit(RLIMIT_NPROC, 0) réussit, puis fork() RÉUSSIT QUAND MÊME
  //
  // Le noyau saute la vérification NPROC pour un processus qui porte
  // CAP_SYS_RESOURCE, ce qui est le cas de tout root en conteneur -- donc de
  // l'arbre de développement de ce projet. Un cas qui asserterait « fork()
  // échoue » serait ROUGE ici et VERT chez l'utilisateur, et le premier
  // réflexe serait de l'affaiblir jusqu'à ce qu'il passe : on aurait alors un
  // test qui passe pour une mauvaise raison, sur la ligne de durcissement la
  // plus sensible du lancement.
  //
  // Ce que le CODE doit faire, c'est poser la limite ; l'appliquer est
  // l'affaire du noyau. C'est donc exactement ça qu'on mesure, et
  // `/proc/self/limits` le dit sans ambiguïté.
  // La ligne vaut « Max processes  <souple>  <dur>  processes », donc le
  // troisième champ est la limite souple. On la fait extraire par l'enfant
  // lui-même : découper la ligne côté C++ ferait porter au test la forme
  // exacte d'un fichier de /proc, qui n'est pas ce qu'on veut vérifier.
  const std::string vu =
      ce_que_lenfant_voit("awk '/^Max processes/{print $3}' /proc/self/limits >&3");
  CHECK_EQ(vu.substr(0, vu.find_first_of(" \n")), std::string("0"));
}

TEST(browser_spawn_bounds_the_address_space) {
  // SURVIVANTE DE CAMPAGNE : rien ne testait RLIMIT_AS avant ce cas -- la
  // mutation qui retirait `borner(RLIMIT_AS, kMaxAddressSpace);` compilait
  // et passait la suite entière. Un moteur compromis sans plafond de mémoire
  // virtuelle peut grossir jusqu'à épuiser la machine avant qu'un autre
  // garde-fou n'intervienne.
  const std::string vu = ce_que_lenfant_voit(
      "awk '/^Max address space/{print $4}' /proc/self/limits >&3");
  CHECK_EQ(vu.substr(0, vu.find_first_of(" \n")), std::string("2147483648"));
}

TEST(browser_spawn_bounds_the_file_size) {
  // SURVIVANTE DE CAMPAGNE À L'ORIGINE (tâche 2), CORRIGÉE À LA TÂCHE 5 :
  // le moteur ne peut plus écrire QUE dans une marge bornée, mais cette
  // marge n'est plus nulle. Depuis que web/renderer/renderer.cpp ouvre son
  // propre Journal (§7), un plafond à zéro octet livrait SIGXFSZ au tout
  // premier `write()` -- le moteur mourait à CHAQUE démarrage, avant même
  // d'écrire sa ligne « demarrage » (voir le commentaire de
  // kEngineMaxFileSize, src/apps/browser/spawn.hpp, et
  // tools/verif_moteur_meurt.py qui l'a trouvé pour de vrai, un test
  // unitaire seul ne le pouvant pas). La valeur ATTENDUE se lit sur la
  // constante elle-même, jamais recopiée en dur : voir aussi
  // browser_spawn_engine_file_size_ceiling_stays_above_the_journal_cap
  // ci-dessous, qui pin le RAPPORT avec kJournalMaxBytes.
  const std::string vu =
      ce_que_lenfant_voit("awk '/^Max file size/{print $4}' /proc/self/limits >&3");
  CHECK_EQ(vu.substr(0, vu.find_first_of(" \n")),
          std::to_string(static_cast<unsigned long long>(kEngineMaxFileSize)));
}

// GARDE-FOU MÉCANIQUE, PAS SEULEMENT UN COMMENTAIRE -- exactement le motif
// que proto.hpp met en garde contre pour kHeaderSize : « deux copies
// entretenues à la main auraient pu diverger sans qu'aucun avertissement du
// compilateur ne le signale ». kEngineMaxFileSize (spawn.hpp) et
// kJournalMaxBytes (daemon/journal.hpp) sont couplés par un commentaire
// depuis le correctif de la tâche 5 ; ce cas-ci VÉRIFIE ce rapport plutôt
// que de le laisser au seul commentaire (qui reste, lui, en place -- il
// explique, ce garde applique).
//
// tests/ n'est pas balayé par tools/couches.py (qui ne scanne que src/) :
// inclure daemon/journal.hpp ici, depuis un fichier de test d'apps/browser,
// ne viole donc aucune règle de couches -- une telle inclusion resterait
// INTERDITE dans spawn.cpp lui-même (voir INTERDIT.add(("apps/browser",
// "daemon")) dans couches.py), qui ne connaît donc PAS kJournalMaxBytes ;
// c'est exactement pourquoi kEngineMaxFileSize porte sa valeur en dur,
// commentée, plutôt que calculée à partir de l'autre.
//
// static_assert, PAS UN CHECK() À L'EXÉCUTION : les deux valeurs sont des
// `inline constexpr` connues au moment de la compilation, donc la
// comparaison peut se faire à la COMPILATION -- un garde qui ne peut même
// pas être sauté par erreur (un filtre de campagne trop étroit, un binaire
// de test jamais relancé) vaut mieux qu'un qui pourrait l'être. Si
// kJournalMaxBytes grossit un jour au-delà de kEngineMaxFileSize, LA
// COMPILATION ÉCHOUE ici, avec le message ci-dessous nommant SIGXFSZ --
// plutôt que de laisser le moteur remourir en silence à chaque démarrage,
// invisible à la suite unitaire (voir browser_spawn_bounds_the_file_size
// ci-dessus, et tools/verif_moteur_meurt.py qui a trouvé ce défaut la
// première fois).
static_assert(sshos::kEngineMaxFileSize > sshos::kJournalMaxBytes,
             "kEngineMaxFileSize (apps/browser/spawn.hpp) doit rester "
             "au-dessus de kJournalMaxBytes (daemon/journal.hpp) : sinon "
             "le premier write() du journal du moteur redepasse "
             "RLIMIT_FSIZE, le noyau leve SIGXFSZ, et le moteur meurt a "
             "chaque demarrage (mesure le 22 aout 2026)");

TEST(browser_spawn_engine_file_size_ceiling_stays_above_the_journal_cap) {
  // Le static_assert ci-dessus EST le garde ; ce cas n'existe que pour que
  // la suite en affiche le nom -- un garde de compilation invisible dans la
  // liste des cas serait plus facile à oublier qu'on l'a posé.
  CHECK(kEngineMaxFileSize > kJournalMaxBytes);
}

TEST(browser_spawn_bounds_core_dumps_to_zero) {
  // Un moteur qui digère du contenu hostile ne doit pas pouvoir laisser un
  // core dump sur le disque de l'utilisateur -- une aubaine pour qui
  // cherche à en extraire des fragments de mémoire.
  //
  // SURVIVANTE DE CAMPAGNE, et d'une nature différente des trois cas
  // voisins (RLIMIT_AS, RLIMIT_FSIZE) : ici, retirer
  // `borner(RLIMIT_CORE, kMaxCore);` du code de production ne changeait
  // RIEN au résultat observé, parce que `ulimit -c` de CETTE machine vaut
  // déjà 0 par défaut (mesuré : `ulimit -c` -> 0, `ulimit -Hc` ->
  // unlimited) -- l'environnement ambiant masquait le réglage explicite. Ce
  // cas remonte donc D'ABORD sa propre limite souple à une valeur non nulle
  // (permis : la limite dure est « unlimited » ici) avant de lancer le
  // moteur, pour que seul le CODE, et non l'environnement, puisse expliquer
  // un « 0 » constaté côté enfant.
  struct rlimit avant {};
  REQUIRE_EQ(::getrlimit(RLIMIT_CORE, &avant), 0);
  struct rlimit releve = avant;
  releve.rlim_cur = 1024 * 1024;
  REQUIRE_EQ(::setrlimit(RLIMIT_CORE, &releve), 0);

  const std::string vu =
      ce_que_lenfant_voit("awk '/^Max core file size/{print $5}' /proc/self/limits >&3");

  ::setrlimit(RLIMIT_CORE, &avant);

  CHECK_EQ(vu.substr(0, vu.find_first_of(" \n")), std::string("0"));
}

TEST(browser_spawn_keeps_our_end_of_the_socket_cloexec) {
  EngineProc p = spawn_engine("/bin/true");
  REQUIRE(p.ok());
  WaitGuard g{p.pid};
  const int flags = ::fcntl(p.sock.get(), F_GETFD);
  REQUIRE(flags >= 0);
  CHECK((flags & FD_CLOEXEC) != 0);
}

TEST(browser_spawn_child_is_reapable_by_a_plain_waitpid) {
  // LE POINT DE LA DECOUPE : un fork() SIMPLE, jamais spawn_detached. Le pid
  // rendu doit être celui du vrai travail, sans quoi Host::watch_child
  // surveillerait un intermédiaire mort en quelques millisecondes.
  EngineProc p = spawn_engine("/bin/true");
  REQUIRE(p.ok());
  int st = 0;
  pid_t vu = -1;
  while ((vu = ::waitpid(p.pid, &st, 0)) < 0 && errno == EINTR) {
  }
  CHECK_EQ(vu, p.pid);
  CHECK(WIFEXITED(st));
  CHECK_EQ(WEXITSTATUS(st), 0);
}

TEST(browser_spawn_closes_stdin_stdout_and_stderr_to_dev_null) {
  // SURVIVANTE DE CAMPAGNE : rien ne testait le geste n° 7 (ni entrée, ni
  // sortie, ni erreur) avant ce cas. Un moteur qui hérite du vrai terminal
  // du démon pourrait y écrire ou en lire -- exactement ce qu'un processus
  // qui ne parle que par son tuyau ne doit jamais pouvoir faire.
  //
  // ASTUCE POUR VOIR LE DESCRIPTEUR 1 : `readlink` doit imprimer sur SA
  // PROPRE sortie standard, qui est justement celle qu'on veut inspecter --
  // la rediriger vers le descripteur 3 pour le rapport la remplacerait
  // avant la lecture. `exec 4>&1 1>&3 3>&4 4>&-` échange donc les
  // descripteurs 1 et 3 : le 3 (le tuyau de rapport) devient le 1 (la sortie
  // normale de readlink, désormais dirigée vers le tuyau), et le 1 ORIGINAL
  // (dev/null, posé par spawn_engine) se retrouve sur le 3, où readlink peut
  // le nommer sans se l'écraser lui-même.
  const std::string vu = ce_que_lenfant_voit(
      "exec 4>&1 1>&3 3>&4 4>&-; "
      "readlink /proc/self/fd/0 /proc/self/fd/3 /proc/self/fd/2");
  CHECK_EQ(vu, std::string("/dev/null\n/dev/null\n/dev/null\n"));
}

TEST(browser_spawn_survives_when_descriptor_three_is_the_lowest_free_one) {
  // RÉGRESSION, TROUVÉE PENDANT CETTE TÂCHE, PAS DANS LE PLAN : la version
  // initiale du code fermait sv[0] APRÈS avoir repositionné sv[1] sur le
  // descripteur 3. Si sv[0] valait DÉJÀ 3 -- ce qui arrive dès que ce
  // numéro est le premier libre, donc à peu près à chaque premier appel
  // d'un processus frais, mesuré ici avec strace -- alors `dup2(sv[1], 3)`
  // fermait sv[0] tout seul en réutilisant son numéro, et le `close(sv[0])`
  // qui suivait fermait alors le tuyau flambant neuf au lieu de ne rien
  // faire. Symptôme observé avant correction : `dash: 3: Bad file
  // descriptor`, et 6 des 9 cas de ce fichier en échec.
  //
  // Ce cas force la collision SANS toucher un descripteur qu'il n'a pas
  // ouvert lui-même (fermer une plage à l'aveugle pourrait casser le
  // harnais, qui tourne dans ce même processus) : une sonde `/dev/null`
  // prend le prochain numéro libre, puis le referme aussitôt. Dans ce
  // projet, rien ne garde un descripteur ouvert au-delà de la portée d'un
  // test (Fd est RAII, WaitGuard récolte), donc cette sonde rend
  // systématiquement 3 -- et le refermer laisse exactement la situation qui
  // faisait échouer le code avant le correctif.
  const int sonde = ::open("/dev/null", O_RDONLY);
  REQUIRE_EQ(sonde, 3);
  ::close(sonde);

  const std::string vu = ce_que_lenfant_voit("printf force3 >&3");
  CHECK_EQ(vu, std::string("force3"));
}

TEST(browser_spawn_never_leaks_the_dev_null_descriptor_above_stderr) {
  // TROUVE PAR LA CAMPAGNE DE MUTATION DE LA TACHE 12 (tools/mutation.py) :
  // retirer `if (devnull > 2) ::close(devnull);` (spawn.cpp) SURVIT a la
  // suite filtree browser_spawn_ -- aucun cas existant n'observait ce
  // descripteur precis. Le devnull ouvert pour peupler 0/1/2 prend le
  // premier numero libre -- ici le 4, puisque 0/1/2 (herites du demon) et 3
  // (le socket, deja repositionne par le dup2 qui precede) sont deja pris
  // -- et rien d'autre ne le referme si cette ligne disparait : un moteur
  // qui ne doit parler QUE par son tuyau (fd 3) heriterait alors d'un
  // quatrieme descripteur qui ne sert plus a rien.
  const std::string vu = ce_que_lenfant_voit(
      "[ -e /proc/self/fd/4 ] && echo LEAK >&3 || echo OK >&3");
  CHECK_EQ(vu, std::string("OK\n"));
}

TEST(browser_spawn_engine_path_is_the_running_image_never_the_installed_one) {
  // LE DÉFAUT (revue finale du jalon 1, I1 de la tranche 3) : le catalogue
  // résolvait le moteur par `daemon_exe_path()`, c'est-à-dire par le CHEMIN
  // installé. C'est la bonne règle pour le CLIENT (relancer le démon NEUF
  // après une mise à jour) et l'inverse de la bonne règle pour le MOTEUR --
  // qui n'est pas un successeur mais un jumeau, sur un protocole privé SANS
  // aucune négociation de version. Un bureau ouvert depuis trois jours,
  // `update:apply`, redémarrage reporté, puis une fenêtre Navigateur : le
  // démon version A lançait la version B comme moteur.
  //
  // TERMOS_EXE EST CE QUE LE LANCEUR INSTALLÉ POSE (tools/install.sh) :
  // pointé ailleurs, il ne doit RIEN changer pour le moteur.
  const EnvGuard faux("TERMOS_EXE", "/bin/true");

  struct stat moteur {};
  struct stat moi {};
  struct stat installe {};
  REQUIRE_EQ(::stat(engine_exe_path().c_str(), &moteur), 0);
  REQUIRE_EQ(::stat("/proc/self/exe", &moi), 0);
  REQUIRE_EQ(::stat("/bin/true", &installe), 0);

  // LE MÊME INODE QUE CE PROCESSUS-CI.
  CHECK_EQ(moteur.st_ino, moi.st_ino);
  CHECK_EQ(moteur.st_dev, moi.st_dev);
  // ET SURTOUT PAS CELUI QUE LE CHEMIN INSTALLÉ DÉSIGNE.
  CHECK(moteur.st_ino != installe.st_ino);

  // LA CONTRE-PREUVE, POUR QUE LA DIVERGENCE SOIT UN CONTRAT ET PAS UN
  // ACCIDENT : `daemon_exe_path()`, lui, SUIT bien TERMOS_EXE. Les deux
  // règles sont opposées, et c'est ça qu'on épingle.
  CHECK_EQ(daemon_exe_path(), std::string("/bin/true"));
}
