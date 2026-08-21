#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace sshos {

// LES PRIMITIVES D'OCTETS DU PROJET : gros-boutiste, longueurs sur 32 bits.
//
// Elles vivaient dans l'espace anonyme de proto.cpp. Elles en sortent parce
// que le lien démon <-> moteur web (src/web/wire/) a besoin EXACTEMENT des
// mêmes, et que deux copies entretenues à la main auraient pu diverger sans
// qu'aucun avertissement du compilateur ne le signale -- c'est mot pour mot
// l'argument que porte déjà le commentaire de kHeaderSize (proto.hpp), et il
// vaut deux fois plus ici, où le second lecteur est le processus le moins
// digne de confiance du système.
//
// EN-TÊTE SEUL, aucune unité de compilation : tout est trivial et appelé
// serré dans les boucles d'encodage.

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

  // LE `hi` NOMMÉ N'EST PAS UN STYLE, C'EST LA CORRECTION D'UN PIÈGE.
  // Écrire `(u8() << 8) | u8()` laisse l'ordre d'évaluation des deux appels
  // NON SÉQUENCÉ : le compilateur a le droit de lire l'octet de poids faible
  // en premier, et le décodeur rendrait alors des entiers à octets inversés
  // sur une autre version de GCC sans qu'une seule ligne du projet n'ait
  // changé. La forme d'origine (proto.cpp) prenait déjà cette précaution ;
  // la déplacer ici sans la comprendre l'aurait perdue.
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
    std::string out{s_.substr(i_, n)};
    i_ += n;
    return out;
  }

  [[nodiscard]] bool ok() const { return ok_; }

  // TOUT a été lu, et rien n'a échoué. C'est le prédicat exact que proto.cpp
  // écrivait `!r.ok || r.i != len` : un corps qui laisse des octets non
  // consommés dans l'enveloppe qu'il a lui-même déclarée est un pair qui
  // viole le protocole qu'il prétend parler -- la « queue » silencieusement
  // avalée par l'ancien `buf_.erase`.
  [[nodiscard]] bool exhausted() const { return ok_ && i_ == s_.size(); }

 private:
  std::string_view s_;
  size_t i_ = 0;
  bool ok_ = true;
};

}  // namespace sshos
