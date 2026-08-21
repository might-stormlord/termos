#include "common/framing.hpp"

#include "common/wirebuf.hpp"

namespace sshos {

void FrameReader::fail() {
  // Le pair a viole le protocole : plus rien de ce qu'il enverra n'est digne
  // de confiance. On efface le tampon (rien a en tirer) plutot que de le
  // laisser grossir en pure perte jusqu'a la fermeture par l'appelant.
  failed_ = true;
  // MUTATION DE CAMPAGNE SURVIVANTE (retirer cette ligne) : equivalence
  // declaree. failed_ court-circuite en tete de peek(), feed() et consume()
  // avant que pos_ ne soit jamais relu -- une valeur de pos_ laissee stale
  // ici est donc inobservable par la suite. Gardee par symetrie avec
  // pending_/buf_ (qui, eux, redeviennent lisibles ailleurs sans passer par
  // failed_ d'abord).
  pos_ = 0;
  pending_ = 0;
  buf_.clear();
  buf_.shrink_to_fit();
}

void FrameReader::compact() {
  // MUTATION DE CAMPAGNE SURVIVANTE (retirer cette garde) : equivalence
  // declaree. Quand pos_ == 0, la branche de liberation ci-dessous exige
  // aussi buf_.size() == 0 (donc capacity() presque toujours < seuil, garde
  // sans effet) et la branche de decalage plus bas voit pos_ * 2 < buf_.size()
  // vrai des que buf_ contient un seul octet -- les deux retournent deja sans
  // rien faire. La garde est un raccourci de lisibilite, pas une condition de
  // correction.
  if (pos_ == 0) return;

  // Cas du tampon totalement vide (pos_ == buf_.size() : plus un seul octet
  // non consomme, rien a preserver). shrink_to_fit() n'est qu'une requete non
  // contraignante cote norme ; l'echange avec une chaine temporaire vide,
  // lui, est l'idiome garanti pour rendre l'allocation. On ne le fait que si
  // la capacite a reellement explose : sur le chemin ordinaire -- vidage
  // complet a chaque lecture -- ce garde-fou ne se declenche jamais, donc pas
  // de cycle libere/realloue sur du trafic normal.
  if (pos_ == buf_.size() && buf_.capacity() >= limits_.release_capacity) {
    std::string{}.swap(buf_);
    pos_ = 0;
    return;
  }

  // On ne decale que lorsqu'au moins la moitie du tampon est du gaspillage
  // deja consomme. Le cout du decalage est alors borne par ce qui vient
  // d'etre consomme : le cout amorti sur tout un drain est LINEAIRE, quel que
  // soit son decoupage en feed(). Un seuil fixe ne suffirait pas -- pres du
  // plafond du tampon il redonnerait le comportement quadratique de
  // l'origine, mesure a 3,4 s pour 128 000 messages. En dessous de quelques
  // kilooctets, decaler le reste coute plus que l'interet de le faire.
  constexpr size_t kCompactMinSize = 4096;
  // MUTATION DE CAMPAGNE SURVIVANTE (le facteur `2`, ex. le remplacer par 3) :
  // limitation documentee, pas une equivalence prouvee. Ce facteur ne change
  // ni le nombre de trames rendues ni failed() -- l'arithmetique de peek()
  // reste correcte quel que soit l'instant ou erase() se declenche (§ voir
  // plus haut). Le seul effet observable est la FORME de la courbe de
  // reallocation de buf_ (plus ou moins d'appels a erase(), de tailles
  // differentes), qui depend de la strategie de croissance non normee de
  // std::string -- exactement le genre de dependance que ce projet refuse de
  // figer dans un test (voir le commentaire de
  // proto_decoder_drains_many_thousands_of_small_messages_exactly,
  // test_proto.cpp, sur les tests chronometres fragiles). kCompactMinSize
  // (juste au-dessus), lui, isole ce facteur de la taille du tampon et EST
  // teste (framing_keeps_reallocation_bounded_across_many_small_drains).
  if (buf_.size() < kCompactMinSize || pos_ * 2 < buf_.size()) return;
  buf_.erase(0, pos_);
  pos_ = 0;
}

void FrameReader::feed(std::string_view bytes) {
  if (failed_) return;  // pair deja felon : ignorer, ne pas agrandir le tampon
  // MUTATION DE CAMPAGNE SURVIVANTE (retirer cette garde) : equivalence
  // declaree. bytes est un std::string_view ; buf_.append(bytes) sur un
  // string_view vide n'ajoute rien et ne peut jamais faire grossir buf_ --
  // la garde documente l'intention mais n'evite aucun effet observable.
  if (bytes.empty()) return;
  if (buf_.size() - pos_ + bytes.size() > limits_.max_buffer) {
    fail();
    return;
  }
  buf_.append(bytes);
}

std::optional<Frame> FrameReader::peek() {
  // MUTATION DE CAMPAGNE SURVIVANTE (retirer cette remise a zero) :
  // equivalence declaree. pos_ ne peut reculer qu'en repassant par fail()
  // (qui remet pending_ a 0 lui-meme) ou compact() (qui ne s'execute qu'apres
  // un consume(), lequel a deja remis pending_ a 0) ; buf_ ne fait que
  // grandir entre deux consume(). Donc un pending_ non nul ici ne peut venir
  // que du MEME en-tete, au MEME pos_, qui vient de le calculer -- cette
  // remise ne fait jamais que reecrire la valeur qu'elle s'appretait deja a
  // recalculer plus bas.
  pending_ = 0;
  if (failed_) return std::nullopt;
  if (buf_.size() - pos_ < kFrameHeaderSize) return std::nullopt;

  ByteReader head(std::string_view(buf_).substr(pos_));
  const uint8_t tag = head.u8();
  const uint32_t len = head.u32();

  // TOUTE L'ARITHMETIQUE QUI SUIT SE FAIT EN size_t. `len` est un uint32_t,
  // jamais melange a un litteral `int` avant d'avoir ete elargi : lui
  // additionner un `5` litteral calculerait en 32 bits et BOUCLERAIT pour une
  // longueur proche de 0xFFFFFFFF. Ce bogue-la a deja ete corrige une fois,
  // pour cette raison precise.
  const size_t declared = kFrameHeaderSize + static_cast<size_t>(len);

  // Un pair qui annonce un message plus gros que ce que le pire cas legitime
  // exige ment ou attaque : on ne prend meme pas la peine d'accumuler les
  // octets pour le decouvrir plus tard, on coupe tout de suite -- sans
  // attendre que le tampon entier atteigne son propre plafond.
  if (len > limits_.max_body) {
    fail();
    return std::nullopt;
  }

  if (buf_.size() - pos_ < declared) return std::nullopt;  // pas encore tout arrive

  pending_ = declared;
  return Frame{tag, std::string_view(buf_).substr(pos_ + kFrameHeaderSize, len)};
}

void FrameReader::consume() {
  // MUTATION DE CAMPAGNE SURVIVANTE (retirer cette garde) : equivalence
  // declaree. Sans peek() prealable (ou apres un premier consume() qui a deja
  // remis pending_ a 0), pending_ == 0 : `pos_ += 0` ne change rien, et
  // compact() avec un pos_ inchange retombe sur les memes retours anticipes
  // qu'a l'appel precedent. La garde documente l'intention (« rien a
  // consommer ») sans empecher un effet que l'arithmetique neutralise deja.
  if (pending_ == 0) return;
  pos_ += pending_;
  pending_ = 0;
  compact();
}

}  // namespace sshos
