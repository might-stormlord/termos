#pragma once

#include <string>
#include <string_view>

#include "web/text/encoding.hpp"

namespace sshos::web::text {

// REPRENABLE, ET C'EST OBLIGATOIRE, PAS UN LUXE : HtmlPage alimente
// l'analyseur par TRANCHES de kFeedSlice octets (§7.6), et une séquence UTF-8
// de trois octets tombe à cheval sur une frontière de tranche dès la première
// page accentuée. Un décodeur sans état la rendrait U+FFFD U+FFFD --
// silencieusement, et seulement sur certaines découpes, donc de façon
// irreproductible.
//
// ⚠️ web/text EST UNE FEUILLE : ce fichier n'inclut RIEN de web/ hors
// web/text. Il ne connaît ni arbre, ni analyseur, ni protocole.
class Decoder {
 public:
  explicit Decoder(Encoding e) : enc_(e) {}

  // ⚠️ ORPHELINE DÉCLARÉE, ABSENTE ELLE AUSSI DES LISTES DU CORPS : rien en
  // production ne demande son encodage à un décodeur qui n'en a qu'un. Son
  // appelant est `HtmlPage::maybe_restart_encoding()`, TÂCHE 3, qui compare
  // l'encodage COURANT à celui que le <meta charset> vient de révéler pour
  // décider s'il faut tout rejouer. CE COMMENTAIRE DOIT ÊTRE RETIRÉ alors.
  [[nodiscard]] Encoding encoding() const { return enc_; }

  // Décode ce qu'il peut, GARDE la séquence incomplète de fin pour le prochain
  // appel. Une séquence MAL FORMÉE devient U+FFFD, jamais un refus : une page
  // à demi lisible bat une page absente.
  [[nodiscard]] std::string decode(std::string_view bytes);

  // VIDE la séquence incomplète restante en U+FFFD, et se laisse rappeler sans
  // rien produire. APPELANT DE PRODUCTION : HtmlPage::layout(), juste avant
  // HtmlParser::close() (§7.6) -- vivant dès cette tâche.
  [[nodiscard]] std::string finish();

 private:
  Encoding enc_;
  std::string pending_;  // la séquence incomplète retenue entre deux appels
};

}  // namespace sshos::web::text
