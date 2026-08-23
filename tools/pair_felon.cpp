// LE PAIR FÉLON, POUR DE VRAI — l'auxiliaire de tools/verif_pair_felon.py.
//
// N'EST PAS COMPILÉ PAR CMake, et ne doit pas l'être : `file(GLOB_RECURSE …
// src/*.cpp)` ne balaie que `src/`, et ce fichier vit sous `tools/` avec les
// sondes. La sonde le compile elle-même dans /var/tmp au moment de s'en
// servir, et refuse de rendre un verdict si elle n'y arrive pas.
//
// CE QU'IL FAIT : un processus du même uid ouvre la socket ABSTRAITE du
// bureau de sonde — ce que n'importe quel processus local peut faire, le
// contrôle de SO_PEERCRED ne restreint pas plus loin —, annonce une enveloppe
// de longueur LÉGALE (32 Mio, le plafond de `sshos::kMaxMessageBytes`) dont le
// corps n'arrivera jamais en entier, puis écrit sans fin.
//
// ⚠️ LE BUT N'EST PAS LE DÉBIT, C'EST DE NE JAMAIS LAISSER LA FILE DE
// RÉCEPTION SE VIDER. Le gel du C1 exige que `read()` ne rende JAMAIS EAGAIN :
// tant qu'il en rend un seul, la boucle de lecture sort par la porte légitime
// et le démon revient à son epoll. Deux leviers, tous deux entre les mains du
// pair et d'aucun autre :
//
//   1. `SO_SNDBUF` poussé au maximum du système. Mesuré ici (wmem_max = 4 Mio,
//      doublé par le noyau → 8 Mio effectifs) : c'est LUI qui fait la
//      différence entre « 7 651 EAGAIN en 3 s » et « ZÉRO ».
//   2. PLUSIEURS écrivains partageant le même descripteur, pour qu'il y en ait
//      toujours un exécutable quand une place se libère.
//
// Mesuré sur cette machine (12 cœurs), boucle de `drain_into()` recopiée face
// à ce pair :
//     6 écrivains, SO_SNDBUF par défaut : 7 651 EAGAIN, plus longue série
//                                         sans EAGAIN 299 ms / 511 Mio
//    11 écrivains, SO_SNDBUF au maximum : ZÉRO EAGAIN en 3 s, 3 569 Mio/s
//
// La première ligne suffit déjà à figer le bureau entier trois dixièmes de
// seconde ; la seconde le fige sans borne.

#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kMaxWriters = 64;
constexpr size_t kBlockBytes = 1u << 20;

// L'ADRESSE ABSTRAITE DU DÉMON : `common/net.cpp` la construit comme
// « termos/<uid>/<boot_id> », et le boot_id d'un démon de sonde est son
// étiquette TERMOS_BOOT_ID.
socklen_t fill_address(sockaddr_un& addr, const char* boot) {
  memset(&addr, 0, sizeof addr);
  addr.sun_family = AF_UNIX;
  char name[108];
  const int n = std::snprintf(name, sizeof name, "termos/%d/%s",
                              static_cast<int>(::getuid()), boot);
  addr.sun_path[0] = '\0';   // abstrait : le premier octet est nul
  memcpy(addr.sun_path + 1, name, static_cast<size_t>(n));
  return static_cast<socklen_t>(sizeof(sa_family_t) + 1 + n);
}

}  // namespace

int main(int argc, char** argv) {
  const char* boot = argc > 1 ? argv[1] : "sonde";
  int writers = argc > 2 ? std::atoi(argv[2]) : 11;
  const double seconds = argc > 3 ? std::atof(argv[3]) : 10.0;
  if (writers < 1) writers = 1;
  if (writers > kMaxWriters) writers = kMaxWriters;

  sockaddr_un addr {};
  const socklen_t len = fill_address(addr, boot);

  const int s = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (s < 0) {
    std::perror("socket");
    return 1;
  }
  if (::connect(s, reinterpret_cast<sockaddr*>(&addr), len) != 0) {
    std::perror("connect");
    return 1;
  }

  // LE LEVIER QUE LE PAIR CONTRÔLE. Le noyau plafonne à wmem_max et double la
  // valeur demandée ; on demande large et on relit ce qu'on a obtenu.
  int wanted = 64 * 1024 * 1024;
  ::setsockopt(s, SOL_SOCKET, SO_SNDBUF, &wanted, sizeof wanted);
  int effective = 0;
  socklen_t l = sizeof effective;
  ::getsockopt(s, SOL_SOCKET, SO_SNDBUF, &effective, &l);

  // L'EN-TÊTE : tag 0, longueur 32 Mio — LÉGALE (c'est exactement
  // `sshos::kMaxMessageBytes`), donc `peek()` ne la refuse pas et le décodeur
  // attend patiemment un corps qui n'arrivera jamais. Le tampon franchit alors
  // `kMaxBufferBytes` et c'est `feed()` — DANS la boucle de lecture — qui
  // déclare le pair félon. Une longueur ILLÉGALE (0xFFFFFFFF) ferait échouer
  // `peek()` dès les cinq premiers octets et le démon fermerait aussitôt :
  // rien ne serait mesuré. Grand-boutien, comme `ByteSink::u32`.
  const unsigned char header[5] = {0, 0x02, 0x00, 0x00, 0x00};
  if (::write(s, header, sizeof header) != static_cast<ssize_t>(sizeof header)) {
    std::perror("write en-tete");
    return 1;
  }
  std::printf("connecte a @termos/%d/%s ; SO_SNDBUF effectif %d ; %d ecrivains\n",
              static_cast<int>(::getuid()), boot, effective, writers);
  std::fflush(stdout);

  // L'en-tete part SEUL : le demon le lit, ne trouve pas de corps complet,
  // et retourne a son epoll sans rien conclure. La charge ne commence qu'a
  // la barriere ci-dessous.

  // ⚠️ UNE BARRIERE, ET C'EST ELLE QUI REND LA SONDE FIABLE. Sans elle, les
  // ecrivains demarrent AU FUR ET A MESURE des fork() : le decodeur du demon
  // peut franchir kMaxBufferBytes avant que les onze soient debout, la file
  // de reception se vide une fois, `read()` rend EAGAIN, la boucle sort par
  // la porte legitime -- et la sonde ne voit rien. Mesure du defaut sur le
  // MEME code casse, sans barriere : 1,01 / 1,71 / 3,60 s puis 2,51 / 1,02 /
  // 3,48 s de silence sur six executions, soit deux verts sur du code casse.
  // Avec la barriere, les onze ecrivains sont deja forkes et ordonnances
  // quand le premier octet de charge part.
  int gate[2] = {-1, -1};
  if (::pipe(gate) != 0) {
    std::perror("pipe");
    return 1;
  }

  std::vector<pid_t> kids;
  kids.reserve(static_cast<size_t>(writers));
  for (int i = 0; i < writers; ++i) {
    const pid_t p = ::fork();
    if (p == 0) {
      ::close(gate[1]);
      char* block = static_cast<char*>(std::malloc(kBlockBytes));
      if (block == nullptr) ::_exit(1);
      memset(block, 0xAB, kBlockBytes);
      char go = 0;
      while (::read(gate[0], &go, 1) < 0 && errno == EINTR) {
      }
      for (;;) {
        if (::write(s, block, kBlockBytes) < 0 && errno != EINTR) ::_exit(0);
      }
    }
    if (p > 0) kids.push_back(p);
  }
  ::close(gate[0]);

  // TOUT LE MONDE PART EN MEME TEMPS.
  for (size_t i = 0; i < kids.size(); ++i) {
    const char go = 1;
    if (::write(gate[1], &go, 1) != 1) break;
  }
  ::close(gate[1]);

  timespec ts {};
  ts.tv_sec = static_cast<time_t>(seconds);
  ts.tv_nsec = static_cast<long>((seconds - static_cast<double>(ts.tv_sec)) * 1e9);
  ::nanosleep(&ts, nullptr);

  // ON RÉCOLTE TOUJOURS : un écrivain oublié continuerait d'inonder le démon
  // de la sonde suivante (« un travail de fond survit au redemarrage »).
  for (const pid_t p : kids) ::kill(p, SIGKILL);
  for (const pid_t p : kids) {
    int st = 0;
    while (::waitpid(p, &st, 0) < 0 && errno == EINTR) {
    }
  }
  ::close(s);
  std::printf("inondation terminee\n");
  return 0;
}
