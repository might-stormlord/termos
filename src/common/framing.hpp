#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sshos {

// L'ENVELOPPE, ET RIEN D'ELLE. 1 octet de tag, 4 octets de longueur, puis le
// corps. Extraite de Decoder::next() (proto.cpp) parce que cette
// arithmetique-la a deja coute DEUX correctifs -- le calcul en 32 bits qui
// bouclait pres de 0xFFFFFFFF, et la queue d'octets avalee par l'ancien
// `buf_.erase` -- et qu'elle allait etre reecrite une seconde fois pour le
// lien du moteur web.
//
// CE QU'ELLE NE DECIDE PAS, ET C'EST DELIBERE : ce qu'on fait d'un tag
// INCONNU. sshos::Decoder le SAUTE, parce que la compatibilite ascendante
// entre un client et un demon d'ages differents est voulue. web::ToEngine-
// Decoder ECHOUE, parce qu'un tag inconnu y veut dire « ce processus n'est
// pas celui que j'ai lance ». Les deux politiques sont justes, elles sont
// OPPOSEES, et c'est a l'appelant de la porter -- pas ici. Un relecteur qui
// voudrait « harmoniser » les deux doit lire le §6.1 de la spec navigateur
// d'abord.

struct FrameLimits {
  // Plafond du corps d'UN message : le champ longueur de l'enveloppe.
  size_t max_body = 0;
  // Plafond de l'extent NON CONSOMME du tampon de reassemblage
  // (buf_.size() - pos_ : les octets deja consommes en tete ne comptent pas).
  size_t max_buffer = 0;
  // Capacite au-dela de laquelle un tampon entierement vide rend sa memoire
  // au lieu de la garder en reserve.
  size_t release_capacity = 0;
};

// 1 octet de tag + 4 octets de longueur.
inline constexpr size_t kFrameHeaderSize = 5;

struct Frame {
  uint8_t tag = 0;
  // POINTE DANS LE TAMPON INTERNE : valide jusqu'au prochain consume(),
  // feed() ou fail(). C'est ce qui evite une copie du corps par message.
  std::string_view body;
};

class FrameReader {
 public:
  explicit FrameReader(FrameLimits limits) : limits_(limits) {}

  void feed(std::string_view bytes);

  // La prochaine enveloppe complete, SANS la consommer. nullopt si le tampon
  // n'en contient pas encore une entiere, ou si le lecteur est en echec.
  [[nodiscard]] std::optional<Frame> peek();

  // Consomme l'enveloppe rendue par le dernier peek(), et INVALIDE le `body`
  // qu'il avait rendu. Sans peek() prealable, ne fait rien.
  void consume();

  [[nodiscard]] bool failed() const { return failed_; }

  // Le pair a viole le protocole. Definitif : peek() ne rendra plus rien et
  // feed() n'agrandira plus le tampon. C'est a l'appelant de fermer la
  // connexion -- le lecteur n'a pas d'autre moyen de le signaler.
  void fail();

  // Diagnostic reserve aux tests : capacite physique du tampon interne.
  size_t buffer_capacity_for_tests() const { return buf_.capacity(); }

 private:
  void compact();

  FrameLimits limits_;
  std::string buf_;
  size_t pos_ = 0;      // octets deja consommes en tete de buf_
  size_t pending_ = 0;  // taille totale de l'enveloppe rendue par peek()
  bool failed_ = false;
};

}  // namespace sshos
