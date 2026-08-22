#include "common/drain.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "common/fd.hpp"
#include "harness.hpp"

using namespace sshos;

namespace {

// LE CONTRAT MINIMAL que drain_into() attend : feed() et failed(). Ce faux
// décodeur échoue APRÈS un nombre d'octets choisi -- exactement comme
// FrameReader, qui ne bascule qu'une fois son tampon au-dessus du plafond.
struct FakeDecoder {
  size_t seen = 0;
  size_t fail_after = 0;   // 0 = ne jamais échouer
  int feeds = 0;

  void feed(std::string_view bytes) {
    if (failed()) return;   // même court-circuit silencieux que FrameReader
    ++feeds;
    seen += bytes.size();
  }
  [[nodiscard]] bool failed() const { return fail_after != 0 && seen >= fail_after; }
};

// UN PAIR QUI A DÉJÀ TOUT ÉCRIT : un memfd rempli de zéros, lu comme
// n'importe quel descripteur. Sa position courante DIT combien d'octets la
// boucle a réellement consommés -- c'est la mesure qui distingue « je
// m'arrête dès que le pair est félon » de « je vide le tuyau jusqu'au
// bout ».
Fd memfd_of(size_t bytes) {
  const int fd = ::memfd_create("faux_pair", MFD_CLOEXEC);
  if (fd < 0) return Fd{};
  if (::ftruncate(fd, static_cast<off_t>(bytes)) != 0) {
    ::close(fd);
    return Fd{};
  }
  return Fd(fd);
}

}  // namespace

TEST(drain_stops_reading_the_moment_the_decoder_declares_the_peer_felon) {
  // LE DÉFAUT QUE CE CAS ÉPINGLE (revue finale du jalon 1, C1/I1) : les deux
  // boucles écrites à la main -- navigateur face au moteur, démon face au
  // client -- ne consultaient jamais failed() entre deux read(). Un pair qui
  // écrit sans fin ne rend jamais EAGAIN : la boucle ne rendait PLUS JAMAIS
  // la main, et l'epoll unique du démon n'était plus consulté du tout.
  constexpr size_t kTotal = 4u * 1024u * 1024u;
  Fd pair = memfd_of(kTotal);
  REQUIRE(pair.get() >= 0);

  FakeDecoder dec;
  dec.fail_after = 256u * 1024u;
  std::vector<char> buf(64u * 1024u);

  const DrainOutcome fin = drain_into(pair.get(), dec, buf.data(), buf.size());

  CHECK(fin == DrainOutcome::Failed);
  CHECK(dec.failed());
  // On s'arrête au PREMIER bloc qui fait basculer le décodeur : 256 Kio à
  // 64 Kio le bloc, pas un octet de plus.
  CHECK_EQ(dec.seen, static_cast<size_t>(256u * 1024u));
  const off_t lus = ::lseek(pair.get(), 0, SEEK_CUR);
  CHECK_EQ(static_cast<size_t>(lus), static_cast<size_t>(256u * 1024u));
  // Et le reste du pair est TOUJOURS LÀ, jamais avalé pour rien.
  CHECK(static_cast<size_t>(lus) < kTotal);
}

TEST(drain_feeds_every_byte_it_read_when_the_decoder_never_fails) {
  constexpr size_t kTotal = 300u * 1024u;
  Fd pair = memfd_of(kTotal);
  REQUIRE(pair.get() >= 0);

  FakeDecoder dec;   // fail_after = 0 : n'échoue jamais
  std::vector<char> buf(64u * 1024u);

  const DrainOutcome fin = drain_into(pair.get(), dec, buf.data(), buf.size());

  CHECK(fin == DrainOutcome::Closed);   // read() rend 0 en fin de fichier
  CHECK_EQ(dec.seen, kTotal);
  CHECK(dec.feeds > 1);                 // vraiment lu en plusieurs blocs
}

TEST(drain_reports_again_when_a_nonblocking_socket_has_nothing_left) {
  int sv[2] = {-1, -1};
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, sv) == 0);
  Fd nous(sv[0]);
  Fd eux(sv[1]);

  const std::string dit = "bonjour";
  REQUIRE(::write(nous.get(), dit.data(), dit.size()) == static_cast<ssize_t>(dit.size()));

  FakeDecoder dec;
  std::vector<char> buf(4096);
  const DrainOutcome fin = drain_into(eux.get(), dec, buf.data(), buf.size());

  CHECK(fin == DrainOutcome::Again);
  CHECK_EQ(dec.seen, dit.size());
}

TEST(drain_reports_the_peer_closing_its_end) {
  int sv[2] = {-1, -1};
  REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, sv) == 0);
  Fd nous(sv[0]);
  Fd eux(sv[1]);

  const std::string dit = "au revoir";
  REQUIRE(::write(nous.get(), dit.data(), dit.size()) == static_cast<ssize_t>(dit.size()));
  nous.reset();   // le pair ferme son bout

  FakeDecoder dec;
  std::vector<char> buf(4096);
  const DrainOutcome fin = drain_into(eux.get(), dec, buf.data(), buf.size());

  // TOUT CE QUI RESTAIT DANS LE TAMPON EST LU AVANT LA FERMETURE : honorer
  // la fermeture d'abord jetterait les derniers octets écrits par le pair.
  CHECK(fin == DrainOutcome::Closed);
  CHECK_EQ(dec.seen, dit.size());
}

TEST(drain_reports_an_error_on_a_descriptor_it_cannot_read) {
  // Un descripteur ouvert en ÉCRITURE SEULE : read() y rend EBADF, ni
  // EAGAIN, ni EINTR, ni une fermeture.
  Fd ecriture(::open("/dev/null", O_WRONLY | O_CLOEXEC));
  REQUIRE(ecriture.get() >= 0);

  FakeDecoder dec;
  std::vector<char> buf(64);
  const DrainOutcome fin = drain_into(ecriture.get(), dec, buf.data(), buf.size());

  CHECK(fin == DrainOutcome::Error);
  CHECK_EQ(dec.seen, static_cast<size_t>(0));
}

namespace {

volatile sig_atomic_t g_alarmes = 0;
void compte_alarme(int) { g_alarmes = g_alarmes + 1; }

// RESTAURE LE GESTIONNAIRE ET LA MINUTERIE, MEME SI UN REQUIRE REND TOT.
// `tests/main.cpp` fait tourner TOUS les cas dans un unique processus
// ouvrier : un gestionnaire de signal laissé en place serait vu par tous
// les cas suivants.
struct AlarmGuard {
  struct sigaction avant {};
  AlarmGuard() {
    struct sigaction sa {};
    sa.sa_handler = compte_alarme;
    ::sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;   // SURTOUT PAS SA_RESTART : c'est tout l'objet du cas
    ::sigaction(SIGALRM, &sa, &avant);
  }
  ~AlarmGuard() {
    itimerval off {};
    ::setitimer(ITIMER_REAL, &off, nullptr);
    ::sigaction(SIGALRM, &avant, nullptr);
  }
  AlarmGuard(const AlarmGuard&) = delete;
  AlarmGuard& operator=(const AlarmGuard&) = delete;
};

// REQUIRE fait un `return;` NU : un enfant non récolté devient un zombie
// que le waitpid(-1) d'un autre fichier ramassera, et le try_reap() qui
// l'attendait recevra ECHILD pour toujours.
struct WaitGuard {
  pid_t pid;
  ~WaitGuard() {
    if (pid <= 0) return;
    int st = 0;
    while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
  }
};

void dors_ms(int ms) {
  timespec ts{ms / 1000, static_cast<long>(ms % 1000) * 1000000L};
  ::nanosleep(&ts, nullptr);
}

}  // namespace

TEST(drain_survives_a_signal_that_interrupts_the_read) {
  // LA SEULE SURVIVANTE DE LA CAMPAGNE DE MUTATION SUR drain.hpp
  // (« EINTR devient une erreur ») -- ET CE N'EST PAS UNE ÉQUIVALENCE : un
  // signal parfaitement ordinaire (SIGCHLD quand un moteur meurt, SIGALRM,
  // SIGWINCH) interrompt un read() bloquant. Traiter EINTR comme une erreur
  // franche fermerait la liaison du client ou du moteur pour un événement
  // qui ne dit rien du pair. Il fallait donc un cas, pas une déclaration.
  int tube[2] = {-1, -1};
  REQUIRE_EQ(::pipe(tube), 0);

  const pid_t enfant = ::fork();
  REQUIRE(enfant >= 0);
  if (enfant == 0) {
    ::close(tube[0]);
    dors_ms(200);                     // BIEN APRÈS l'alarme : read() est bloqué
    const ssize_t ecrit = ::write(tube[1], "abc", 3);
    (void)ecrit;
    dors_ms(50);
    ::close(tube[1]);                 // puis la fermeture, donc l'EOF
    ::_exit(0);
  }
  const WaitGuard recolte{enfant};
  Fd lecture(tube[0]);
  ::close(tube[1]);                   // sans quoi l'EOF n'arriverait jamais

  g_alarmes = 0;
  const AlarmGuard alarme;
  itimerval t {};
  t.it_value.tv_usec = 50000;         // 50 ms : pendant que read() dort
  REQUIRE_EQ(::setitimer(ITIMER_REAL, &t, nullptr), 0);

  FakeDecoder dec;
  std::vector<char> buf(64);
  const DrainOutcome fin = drain_into(lecture.get(), dec, buf.data(), buf.size());

  // LA PRÉMISSE, VÉRIFIÉE ET PAS SUPPOSÉE : sans alarme reçue, ce cas ne
  // mesurerait rien et passerait au vert sous le mutant.
  CHECK(g_alarmes > 0);
  CHECK(fin == DrainOutcome::Closed);
  CHECK_EQ(dec.seen, static_cast<size_t>(3));
}
