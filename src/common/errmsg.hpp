#pragma once

#include <cstring>
#include <string>

namespace sshos {

// LE MESSAGE D'UN errno, EN CHAINE. Une ligne, et elle a deux appelants :
// Pty::spawn, qui l'a écrite, et spawn_engine, qui lance le moteur web.
//
// Elle sort de l'espace anonyme de pty.cpp plutôt que d'y être recopiée : ce
// projet a déjà payé une duplication silencieuse de ce genre
// (Files::display_label, défaut n° 9 du §9 bis), et un helper d'une ligne est
// exactement ce qu'on recopie sans y penser.
//
// Le nom garde le suffixe `_fr` de l'origine, qui annonce que la sortie suit
// la locale du processus : sur ce projet, c'est du français.
inline std::string strerror_fr(int errnum) {
  return std::string(std::strerror(errnum));
}

}  // namespace sshos
