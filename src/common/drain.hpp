#pragma once

#include <errno.h>
#include <unistd.h>

#include <cstddef>
#include <string_view>

namespace sshos {

// CE QUE LA LECTURE A RENCONTRÉ EN RENDANT LA MAIN. Chaque appelant en tire
// SA politique -- le démon ferme le client sur `Error`, le navigateur ne
// déclare rien de plus -- mais aucun des deux ne décide plus lui-même QUAND
// s'arrêter de lire.
enum class DrainOutcome {
  Again,   // EAGAIN/EWOULDBLOCK : plus rien à lire pour ce tour
  Closed,  // read() a rendu 0 : le pair a fermé son bout
  Failed,  // le décodeur a déclaré le pair félon : on ARRÊTE de lire
  Error,   // read() a échoué autrement qu'EINTR/EAGAIN
};

// LA BOUCLE DE LECTURE, UNE SEULE FOIS POUR LES DEUX FRONTIÈRES.
//
// Elle existe parce que les deux copies écrites à la main avaient le MÊME
// trou, et que ce trou est un GEL DÉFINITIF du bureau entier : ni l'une ni
// l'autre ne consultait `dec.failed()` entre deux `read()`. Or
// `FrameReader::feed()` court-circuite en silence dès l'échec
// (common/framing.cpp) -- les octets sont jetés, la boucle continue, et un
// pair qui écrit SANS FIN ne rend jamais EAGAIN. Le seul epoll du démon
// n'est alors plus jamais consulté : plus un terminal servi, plus une touche
// traitée, plus une fenêtre repeinte, et 100 % d'un cœur. Mesuré à 4,0 Gio
// jetés en 3 s APRÈS que le décodeur ait su -- revue finale du jalon 1,
// tranche 1, C1/I1.
//
// ⚠️ LE CÔTÉ QUI PARSAIT LE PAIR DE CONFIANCE (RendererCore::pump, dans le
// moteur) TESTAIT, LUI. Les deux qui parsaient le pair le moins fiable --
// le navigateur face au moteur, le démon face au client -- ne testaient pas.
// La protection était du mauvais côté de la frontière que ce jalon existe
// pour défendre ; c'est cette asymétrie-là que cette fonction supprime.
//
// `Decoder` est un patron parce que les deux frontières n'ont pas le même
// décodeur (`sshos::Decoder` sur le lien client, `web::FromEngineDecoder` sur
// le lien moteur) et n'ont aucune raison d'en partager un : seul le CONTRAT
// est commun -- `feed(string_view)` et `[[nodiscard]] failed()`.
template <class Decoder>
[[nodiscard]] DrainOutcome drain_into(int fd, Decoder& dec, char* buf, size_t cap) {
  for (;;) {
    const ssize_t n = ::read(fd, buf, cap);
    if (n > 0) {
      dec.feed(std::string_view(buf, static_cast<size_t>(n)));
      // LA LIGNE QUI MANQUAIT AUX DEUX COPIES. Sans elle, la seule sortie
      // de cette boucle est la bonne volonté du pair.
      if (dec.failed()) return DrainOutcome::Failed;
      continue;
    }
    if (n == 0) return DrainOutcome::Closed;
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) return DrainOutcome::Again;
    return DrainOutcome::Error;
  }
}

}  // namespace sshos
