#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace sshos {

// LES PRIMITIVES D'OCTETS DU PROJET : gros-boutiste, longueurs sur 32 bits.
//
// Elles vivaient dans l'espace anonyme de proto.cpp. Elles en sortent parce
// que le lien demon <-> moteur web (src/web/wire/) a besoin EXACTEMENT des
// memes, et que deux copies entretenues a la main auraient pu diverger sans
// qu'aucun avertissement du compilateur ne le signale -- c'est mot pour mot
// l'argument que porte deja le commentaire de kHeaderSize (proto.hpp), et il
// vaut deux fois plus ici, ou le second lecteur est le processus le moins
// digne de confiance du systeme.
//
// EN-TETE SEUL, aucune unite de compilation : tout est trivial et appele
// serre dans les boucles d'encodage.

class ByteSink {
 public:
  explicit ByteSink(std::string& out) : out_(&out) {}

  void u8(uint8_t v) { *out_ += static_cast<char>(v); }
  void u16(uint16_t v) {
    u8(static_cast<uint8_t>(v >> 8));
    u8(static_cast<uint8_t>(v & 0xFF));
  }
  void u32(uint32_t v) {
    u16(static_cast<uint16_t>(v >> 16));
    u16(static_cast<uint16_t>(v & 0xFFFF));
  }

  // Longueur sur 32 bits, puis les octets bruts.
  void str(std::string_view s) {
    u32(static_cast<uint32_t>(s.size()));
    out_->append(s);
  }

 private:
  std::string* out_;
};

class ByteReader {
 public:
  explicit ByteReader(std::string_view s) : s_(s) {}

  uint8_t u8() {
    if (i_ + 1 > s_.size()) { ok_ = false; return 0; }
    return static_cast<uint8_t>(s_[i_++]);
  }

  // LE `hi` NOMME N'EST PAS UN STYLE, C'EST LA CORRECTION D'UN PIEGE.
  // Ecrire `(u8() << 8) | u8()` laisse l'ordre d'evaluation des deux appels
  // NON SEQUENCE : le compilateur a le droit de lire l'octet de poids faible
  // en premier, et le decodeur rendrait alors des entiers a octets inverses
  // sur une autre version de GCC sans qu'une seule ligne du projet n'ait
  // change. La forme d'origine (proto.cpp) prenait deja cette precaution ;
  // la deplacer ici sans la comprendre l'aurait perdue.
  uint16_t u16() {
    const uint16_t hi = u8();
    return static_cast<uint16_t>((hi << 8) | u8());
  }
  uint32_t u32() {
    const uint32_t hi = u16();
    return (hi << 16) | u16();
  }

  std::string str() {
    const uint32_t n = u32();
    if (!ok_ || i_ + n > s_.size()) { ok_ = false; return {}; }
    std::string out(s_.substr(i_, n));
    i_ += n;
    return out;
  }

  bool ok() const { return ok_; }
  size_t pos() const { return i_; }

  // TOUT a ete lu, et rien n'a echoue. C'est le predicat exact que proto.cpp
  // ecrivait `!r.ok || r.i != len` : un corps qui laisse des octets non
  // consommes dans l'enveloppe qu'il a lui-meme declaree est un pair qui
  // viole le protocole qu'il pretend parler -- la « queue » silencieusement
  // avalee par l'ancien `buf_.erase`.
  [[nodiscard]] bool exhausted() const { return ok_ && i_ == s_.size(); }

 private:
  std::string_view s_;
  size_t i_ = 0;
  bool ok_ = true;
};

}  // namespace sshos
