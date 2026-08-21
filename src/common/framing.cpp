#include "common/framing.hpp"

#include "common/wirebuf.hpp"

namespace sshos {

void FrameReader::fail() {
  // Le pair a violé le protocole : plus rien de ce qu'il enverra n'est digne
  // de confiance. On efface le tampon (rien à en tirer) plutôt que de le
  // laisser grossir en pure perte jusqu'à la fermeture par l'appelant.
  failed_ = true;
  // MUTATION DE CAMPAGNE SURVIVANTE (retirer cette ligne) : équivalence
  // déclarée. failed_ court-circuite en tête de peek(), feed() et consume()
  // avant que pos_ ne soit jamais relu -- une valeur de pos_ laissée stale
  // ici est donc inobservable par la suite. Gardée par symétrie avec
  // pending_/buf_ (qui, eux, redeviennent lisibles ailleurs sans passer par
  // failed_ d'abord).
  pos_ = 0;
  pending_ = 0;
  buf_.clear();
  buf_.shrink_to_fit();
}

void FrameReader::compact() {
  // MUTATION DE CAMPAGNE SURVIVANTE (retirer cette garde) : équivalence
  // déclarée. Quand pos_ == 0, la branche de libération ci-dessous exige
  // aussi buf_.size() == 0 (donc capacity() presque toujours < seuil, garde
  // sans effet) et la branche de décalage plus bas voit pos_ * 2 < buf_.size()
  // vrai dès que buf_ contient un seul octet -- les deux retournent déjà sans
  // rien faire. La garde est un raccourci de lisibilité, pas une condition de
  // correction.
  if (pos_ == 0) return;

  // Cas du tampon totalement vide (pos_ == buf_.size() : plus un seul octet
  // non consommé, rien à préserver). shrink_to_fit() n'est qu'une requête non
  // contraignante côté norme ; l'échange avec une chaîne temporaire vide,
  // lui, est l'idiome garanti pour rendre l'allocation. On ne le fait que si
  // la capacité a réellement explosé : sur le chemin ordinaire -- vidage
  // complet à chaque lecture -- ce garde-fou ne se déclenche jamais, donc pas
  // de cycle libère/réalloue sur du trafic normal.
  if (pos_ == buf_.size() && buf_.capacity() >= limits_.release_capacity) {
    std::string{}.swap(buf_);
    pos_ = 0;
    return;
  }

  // On ne décale que lorsqu'au moins la moitié du tampon est du gaspillage
  // déjà consommé. Le coût du décalage est alors borné par ce qui vient
  // d'être consommé : le coût amorti sur tout un drain est LINÉAIRE, quel que
  // soit son découpage en feed(). Un seuil fixe ne suffirait pas -- près du
  // plafond du tampon il redonnerait le comportement quadratique de
  // l'origine, mesuré à 3,4 s pour 128 000 messages. En dessous de quelques
  // kilooctets, décaler le reste coûte plus que l'intérêt de le faire.
  constexpr size_t kCompactMinSize = 4096;
  // MUTATION DE CAMPAGNE SURVIVANTE (le facteur `2`, ex. le remplacer par 3) :
  // limitation documentée, pas une équivalence prouvée. Ce facteur ne change
  // ni le nombre de trames rendues ni failed() -- l'arithmétique de peek()
  // reste correcte quel que soit l'instant où erase() se déclenche (§ voir
  // plus haut). Le seul effet observable est la FORME de la courbe de
  // réallocation de buf_ (plus ou moins d'appels à erase(), de tailles
  // différentes), qui dépend de la stratégie de croissance non normée de
  // std::string -- exactement le genre de dépendance que ce projet refuse de
  // figer dans un test (voir le commentaire de
  // proto_decoder_drains_many_thousands_of_small_messages_exactly,
  // test_proto.cpp, sur les tests chronométrés fragiles). kCompactMinSize
  // (juste au-dessus), lui, isole ce facteur de la taille du tampon et EST
  // testé (framing_keeps_reallocation_bounded_across_many_small_drains).
  if (buf_.size() < kCompactMinSize || pos_ * 2 < buf_.size()) return;
  buf_.erase(0, pos_);
  pos_ = 0;
}

void FrameReader::feed(std::string_view bytes) {
  if (failed_) return;  // pair déjà félon : ignorer, ne pas agrandir le tampon
  // MUTATION DE CAMPAGNE SURVIVANTE (retirer cette garde) : équivalence
  // déclarée. bytes est un std::string_view ; buf_.append(bytes) sur un
  // string_view vide n'ajoute rien et ne peut jamais faire grossir buf_ --
  // la garde documente l'intention mais n'évite aucun effet observable.
  if (bytes.empty()) return;
  if (buf_.size() - pos_ + bytes.size() > limits_.max_buffer) {
    fail();
    return;
  }
  buf_.append(bytes);
}

std::optional<Frame> FrameReader::peek() {
  // MUTATION DE CAMPAGNE SURVIVANTE (retirer cette remise à zéro) :
  // équivalence déclarée. pos_ ne peut reculer qu'en repassant par fail()
  // (qui remet pending_ à 0 lui-même) ou compact() (qui ne s'exécute qu'après
  // un consume(), lequel a déjà remis pending_ à 0) ; buf_ ne fait que
  // grandir entre deux consume(). Donc un pending_ non nul ici ne peut venir
  // que du MÊME en-tête, au MÊME pos_, qui vient de le calculer -- cette
  // remise ne fait jamais que réécrire la valeur qu'elle s'apprêtait déjà à
  // recalculer plus bas.
  pending_ = 0;
  if (failed_) return std::nullopt;
  if (buf_.size() - pos_ < kFrameHeaderSize) return std::nullopt;

  ByteReader head(std::string_view(buf_).substr(pos_));
  const uint8_t tag = head.u8();
  const uint32_t len = head.u32();

  // TOUTE L'ARITHMÉTIQUE QUI SUIT SE FAIT EN size_t. `len` est un uint32_t,
  // jamais mélangé à un littéral `int` avant d'avoir été élargi : lui
  // additionner un `5` littéral calculerait en 32 bits et BOUCLERAIT pour une
  // longueur proche de 0xFFFFFFFF. Ce bogue-là a déjà été corrigé une fois,
  // pour cette raison précise.
  const size_t declared = kFrameHeaderSize + static_cast<size_t>(len);

  // Un pair qui annonce un message plus gros que ce que le pire cas légitime
  // exige ment ou attaque : on ne prend même pas la peine d'accumuler les
  // octets pour le découvrir plus tard, on coupe tout de suite -- sans
  // attendre que le tampon entier atteigne son propre plafond.
  if (len > limits_.max_body) {
    fail();
    return std::nullopt;
  }

  if (buf_.size() - pos_ < declared) return std::nullopt;  // pas encore tout arrivé

  pending_ = declared;
  return Frame{tag, std::string_view(buf_).substr(pos_ + kFrameHeaderSize, len)};
}

void FrameReader::consume() {
  // MUTATION DE CAMPAGNE SURVIVANTE (retirer cette garde) : équivalence
  // déclarée. Sans peek() préalable (ou après un premier consume() qui a déjà
  // remis pending_ à 0), pending_ == 0 : `pos_ += 0` ne change rien, et
  // compact() avec un pos_ inchangé retombe sur les mêmes retours anticipés
  // qu'à l'appel précédent. La garde documente l'intention (« rien à
  // consommer ») sans empêcher un effet que l'arithmétique neutralise déjà.
  if (pending_ == 0) return;
  pos_ += pending_;
  pending_ = 0;
  compact();
}

}  // namespace sshos
