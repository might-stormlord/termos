#include "common/drain.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/socket.h>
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
