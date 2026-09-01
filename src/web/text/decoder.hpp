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

  // APPELANT DE PRODUCTION : HtmlPage::maybe_restart_encoding() (tâche 3),
  // qui compare l'encodage COURANT à celui que le <meta charset> tardif vient
  // de révéler (TreeBuilder::discovered_encoding()) pour décider s'il faut
  // tout rejouer.
  [[nodiscard]] Encoding encoding() const { return enc_; }

  // Décode ce qu'il peut, GARDE la séquence incomplète de fin pour le prochain
  // appel. Une séquence MAL FORMÉE devient U+FFFD, jamais un refus : une page
  // à demi lisible bat une page absente.
  //
  // ⚠️ windows-1252 NE GARDE JAMAIS RIEN : les 256 octets ont une image
  // (windows1252_high()), donc aucune séquence n'y est jamais incomplète ni
  // invalide. `pending_` reste vide pour cet encodage d'un bout à l'autre du
  // document.
  [[nodiscard]] std::string decode(std::string_view bytes);

  // VIDE la séquence incomplète restante en U+FFFD, et se laisse rappeler sans
  // rien produire. APPELANT DE PRODUCTION : HtmlPage::layout(), juste avant
  // HtmlParser::close() (§7.6) -- vivant dès cette tâche.
  [[nodiscard]] std::string finish();

 private:
  Encoding enc_;
  std::string pending_;  // la séquence incomplète retenue entre deux appels
  // LE BOM SE RETIRE UNE FOIS, ET SEULEMENT EN TÊTE DU DOCUMENT. Un U+FEFF
  // plus loin dans le flux est un caractère ORDINAIRE, et le retirer serait
  // une perte de contenu -- exactement ce que ce décodeur s'interdit partout
  // ailleurs. Ne s'applique qu'à l'encodage UTF-8 : un BOM UTF-8 en tête d'une
  // page windows-1252 aurait déjà fait gagner UTF-8 dans decide() (§6, le BOM
  // gagne toujours), donc cette classe n'a jamais à le reconnaître dans
  // l'autre branche.
  bool at_start_ = true;
};

}  // namespace sshos::web::text
