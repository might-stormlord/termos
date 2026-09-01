#include "web/text/decoder.hpp"

#include "common/utf8.hpp"

namespace sshos::web::text {
namespace {

// Longueur NOMINALE d'une séquence d'après son octet de tête. Un octet de
// continuation isolé ou un 0xF8+ vaut 1 : une erreur d'un octet, un U+FFFD.
size_t nominal_length(unsigned char b) {
  if (b < 0x80) return 1;
  if ((b & 0xE0) == 0xC0) return 2;
  if ((b & 0xF0) == 0xE0) return 3;
  if ((b & 0xF8) == 0xF0) return 4;
  return 1;
}

bool is_continuation(unsigned char b) { return (b & 0xC0) == 0x80; }

}  // namespace

std::string Decoder::decode(std::string_view bytes) {
  // ⚠️ WINDOWS-1252 NE PEUT PAS ÉCHOUER : les 256 octets ont une image
  // (windows1252_high()), donc ni séquence incomplète à garder, ni U+FFFD à
  // produire. Un décodeur symétrique de celui d'UTF-8 « par prudence » aurait
  // ajouté deux chemins qu'aucun octet ne peut jamais atteindre. Et AUCUNE
  // logique de BOM ici : un vrai BOM UTF-8 en tête aurait déjà fait gagner
  // UTF-8 dans decide() (le BOM gagne toujours, §6) -- cette branche ne voit
  // donc jamais un document qui en porte un.
  if (enc_ == Encoding::Windows1252) {
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const char b : bytes) {
      out += encode_utf8(windows1252_high(static_cast<uint8_t>(b)));
    }
    at_start_ = false;
    return out;
  }

  // LA QUEUE RETENUE EST RECOLLÉE DEVANT, ET UNE SEULE FOIS : la copie coûte
  // au plus trois octets par tranche de kFeedSlice.
  std::string tampon;
  std::string_view src = bytes;
  if (!pending_.empty()) {
    tampon.reserve(pending_.size() + bytes.size());
    tampon = pending_;
    tampon.append(bytes);
    pending_.clear();
    src = tampon;
  }

  std::string out;
  out.reserve(src.size());
  size_t i = 0;
  while (i < src.size()) {
    const auto lead = static_cast<unsigned char>(src[i]);
    const size_t need = nominal_length(lead);
    if (src.size() - i < need) {
      // ⚠️ ON NE RETIENT QUE CE QUI PEUT ENCORE DEVENIR VALIDE. Retenir une
      // queue DÉJÀ fautive (« E2 41 ») ferait disparaître le 'A' : finish()
      // n'émet qu'UN U+FFFD et jetterait le reste. Le défaut serait un
      // caractère perdu en fin de tranche, une fois sur mille tranches.
      bool completable = true;
      for (size_t k = i + 1; k < src.size(); ++k) {
        if (!is_continuation(static_cast<unsigned char>(src[k]))) {
          completable = false;
          break;
        }
      }
      if (completable) {
        pending_.assign(src.substr(i));
        return out;
      }
      out += encode_utf8(0xFFFD);
      at_start_ = false;
      ++i;
      continue;
    }
    char32_t cp = 0;
    // utf8_decode() est le décodeur DURCI du dépôt (common/utf8.cpp) : il
    // rejette surrogates, sur-longues et > 10FFFF en rendant U+FFFD, et il ne
    // rend JAMAIS 0. Ne pas en écrire un second ici : il y en a déjà eu deux
    // dans ce dépôt, et c'est l'extraction qui les a réduits à un.
    const size_t used = utf8_decode(src, i, cp);
    if (at_start_) {
      // ⚠️ CE GARDE NE S'ÉVALUE QU'UNE FOIS PAR DOCUMENT (`at_start_` bascule
      // ici quel que soit `cp`), et c'est ce qui empêche un SECOND U+FEFF,
      // plus loin dans le flux, de disparaître à son tour : la norme n'en
      // retire qu'un, en tête.
      at_start_ = false;
      if (cp == 0xFEFF) {
        i += used;
        continue;
      }
    }
    out += encode_utf8(cp);
    i += used;
  }
  return out;
}

std::string Decoder::finish() {
  if (pending_.empty()) return {};
  pending_.clear();
  return encode_utf8(0xFFFD);
}

}  // namespace sshos::web::text
