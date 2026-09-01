#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "web/dom/write_outcome.hpp"

namespace sshos::web::html {

// LE FLUX D'ENTRÉE DU TOKENISEUR, ET LE SEUL ÉTAT QUE CELUI-CI EN GARDE : UN
// `size_t`. Jamais un pointeur, jamais un itérateur, jamais un string_view --
// c'est CETTE contrainte, et elle seule, qui rend document.write() possible
// sans réécrire les 77 états.
//
// ⚠️ CE FLUX EST DÉJÀ DÉCODÉ (web/text). Une étendue source désigne un
// décalage dans le texte UTF-8 DÉCODÉ, pas dans les octets du réseau. Sur une
// page windows-1252 (tâche 3) les deux diffèrent, et c'est le flux décodé qui
// fait foi, parce que c'est lui que text_in_range() doit rendre à
// l'utilisateur.
//
// ⚠️ IL EST LA SOURCE DE VÉRITÉ UNIQUE DES DÉCALAGES : HtmlPage n'en garde
// AUCUNE seconde copie du texte décodé.
//
// LE THÉORÈME DE STABILITÉ (§4.6), ET C'EST LUI QUI PORTE TOUT LE RESTE :
// AUCUN OCTET DÉJÀ CONSOMMÉ NE BOUGE JAMAIS. Une insertion tombe toujours à un
// indice `>= pos_`, donc aucune étendue source déjà remise au DOM ou à la
// liste d'affichage ne devient fausse, donc `SourcePos{size_t}` -- figé au J1,
// lu par text_in_range() et source_at() -- survit à document.write().
//
// ⚠️ ET L'INVARIANT QUI LE REND VRAI EST `ip >= pos_` POUR CHAQUE POINT
// D'INSERTION VIVANT. Il tient parce que RIEN NE CONSOMME entre un
// push_insertion_point() et son pop : `pump()` n'est jamais réentrée (§4.5),
// donc le tokeniseur est à l'arrêt pendant toute l'exécution d'un script. Le
// WHATWG, lui, fait tokeniser document.write() elle-même jusqu'au point
// d'insertion ; ce jalon a tranché l'inverse, et c'est CETTE décision qui rend
// l'invariant vrai. La violer rendrait `compact()` faux par débordement de
// `size_t` -- pas subtilement faux, catastrophiquement.
class InputStream {
 public:
  // AJOUTE DES OCTETS À LA FIN. Porte du Loader au J2, du réseau au J5a.
  //
  // ⚠️ IGNORÉ APRÈS close(). close() dit « plus rien ne VIENDRA » -- du
  // réseau. Un document.write au point d'insertion n'est PAS du réseau : il
  // vient du document lui-même, et le WHATWG l'autorise pendant toute
  // l'analyse. Confondre les deux gèlerait le J3 sur une page dont le dernier
  // script écrit.
  // Cas : web_html_input_stream_append_after_close_is_ignored_but_a_write_is_not
  void append(std::string_view utf8);

  void close() { closed_ = true; }                 // plus rien ne viendra
  [[nodiscard]] bool closed() const { return closed_; }

  [[nodiscard]] int next() {                       // consomme un octet, -1 si épuisé
    if (pos_ >= buf_.size()) return -1;
    const int c = static_cast<unsigned char>(buf_[pos_++]);
    compact();
    return c;
  }

  // REGARDE k OCTETS DEVANT SANS CONSOMMER.
  // ⚠️ -1 NE VEUT PAS DIRE « fin du document » : il faut lire closed() pour
  // trancher. Voir l'en-tête du tokeniseur, qui le fait à trois endroits.
  // ⚠️ `pos_ + k` PEUT DÉBORDER si un appelant passe un k absurde :
  // comparer par SOUSTRACTION du côté sûr, jamais par addition.
  // `buf_.size() >= pos_` est un invariant de cette classe (unconsume ne
  // descend pas sous zéro, next() n'avance que sous la borne).
  [[nodiscard]] int peek(size_t k = 0) const {
    if (k >= buf_.size() - pos_) return -1;
    return static_cast<unsigned char>(buf_[pos_ + k]);
  }

  // ⚠️ ORPHELINE DÉCLARÉE, ET ELLE N'ÉTAIT DANS AUCUNE LISTE : le tokeniseur
  // ne l'appelle JAMAIS. Il « reconsomme » comme la norme le dit -- en NE
  // consommant pas : il lit par `peek()` et n'avance qu'une fois l'état
  // choisi, donc il n'a jamais à revenir en arrière. Elle est livrée ici parce
  // que `pos_` est le seul état du flux et que le sens de « revenir en
  // arrière » se décide avec lui, pas après.
  // ⚠️ ET CE PARAGRAPHE EST CORRIGÉ PAR LE RECOMPTE DE LA TÂCHE 12 : il
  // promettait un appelant de production « à la TÂCHE 5, la référence de
  // caractère », et exigeait son propre retrait ce jour-là. LA TÂCHE 5 N'A
  // PRODUIT AUCUN APPELANT -- `grep -rn unconsume src/` ne rend que cette
  // définition et deux commentaires ; la référence de caractère, écrite, passe
  // par `peek()` et `temp_`, jamais par un retour en arrière. Une exigence de
  // retrait datée d'une tâche qui n'a pas livré l'appelant se périme en
  // silence : elle est remplacée par la vraie, sans date.
  // ⚠️ ET `atteignabilite.py` NE LA VERRA JAMAIS -- elle est définie EN LIGNE
  // dans cet en-tête (angle mort documenté de l'outil). Le seul filet est ce
  // paragraphe. RETIRER CE PARAGRAPHE le jour où un appelant de production
  // existe.
  void unconsume(size_t n = 1) { pos_ -= (n < pos_ ? n : pos_); }

  // LE DÉCALAGE DOCUMENT DU CURSEUR -- `base_ + pos_`, jamais `pos_` seul :
  // la compaction fait avancer `base_` d'autant qu'elle retire d'octets en
  // tête, et c'est ce qui empêche pos() de repartir en arrière.
  [[nodiscard]] size_t pos() const { return base_ + pos_; }

  // AJOUTE DES OCTETS AU POINT D'INSERTION -- devant tout ce qui n'est pas
  // encore consommé, derrière tout ce qui l'est. LA PORTE DE document.write().
  //
  // ⚠️ ORPHELINE DÉCLARÉE (§15.1, n° 1). SON FUTUR APPELANT DE PRODUCTION :
  // `DomHost::call_method(n, "write", …)` -> `HtmlParser::document_write()`,
  // au **J3**, quand `web/bind` existera. INDIFFÉRABLE : c'est elle qui DÉCIDE
  // la représentation du tampon. Tampon plat + point d'insertion => théorème de
  // stabilité => `SourcePos{size_t}` (figé au J1) survit. La reporter, c'est
  // écrire le tokeniseur contre un string_view immuable puis découvrir au J3
  // qu'une insertion invalide chaque SourceSpan et chaque col_source -- donc
  // réécrire SourcePos, donc Page, donc renderer.cpp, donc la sélection.
  // ⚠️ RETIRER CE PARAGRAPHE le jour où `web/bind` l'appelle.
  //
  // ⚠️ LE POINT D'INSERTION AVANCE DE utf8.size() APRÈS L'ÉCRITURE. C'est la
  // sémantique WHATWG (« insérer juste AVANT le point d'insertion »), et elle
  // se rate SILENCIEUSEMENT si on insère bêtement à pos_ :
  // write("<b>"); write("gras") sortirait alors « gras<b> ». DEUX des trois
  // conceptions indépendantes ont fait exactement cette faute.
  // Cas : web_html_oracle_o2_two_writes_come_out_in_order
  [[nodiscard]] dom::WriteOutcome write_at_insertion_point(std::string_view utf8);

  // OUVRE / FERME LE POINT D'INSERTION.
  // ⚠️ C'EST UNE PILE, PAS UNE CASE. Le WHATWG exige de SAUVER et RESTAURER le
  // point d'insertion autour de l'exécution d'un script : un document.write
  // imbriqué a besoin de la pile. Une std::optional unique perd le point du
  // script englobant, et le write suivant atterrit au mauvais endroit -- en
  // silence.
  // ⚠️ ORPHELINES DÉCLARÉES, MÊME ENTRÉE QUE CI-DESSUS. Appelant de
  // production : `HtmlParser::pump()` sur `Action::RunScript` (push) et
  // `HtmlParser::resume_after_script()` (pop), **tâche 9** -- la branche
  // `RunScript` n'a pas encore de producteur. RETIRER CE PARAGRAPHE alors.
  void push_insertion_point();
  void pop_insertion_point();
  [[nodiscard]] bool has_insertion_point() const;

  // LA BORNE DE document.write(), symétrique de Loader::kMaxFileBytes.
  // ⚠️ VALEUR PROVISOIRE, NON MESURÉE, ET DÉCLARÉE TELLE : elle borne un coût
  // en O(queue non consommée) par écriture. À MESURER AU J3 avec le protocole
  // de kMaxFileBytes -- dix passes, minimum ET maximum rapportés SÉPARÉMENT --
  // avant d'être citée comme un fait.
  static constexpr size_t kMaxWrittenBytes = 8u * 1024u * 1024u;

  // LES QUATRE COUTURES DE TEST, suffixées `_for_tests` selon la convention du
  // dépôt : le second passage de balayage.py signale une API `_for_tests` que
  // plus aucun test n'appelle, un nom nu échapperait aux DEUX passages.
  // ⚠️ set_compact_at_for_tests() N'EST PAS UN CONFORT : à 64 Kio, AUCUNE
  // fixture n'atteint une compaction pendant qu'une insertion est vivante,
  // donc le rebasage (3) n'aurait aucun cas discriminant. C'est la spec qui
  // l'exige (§16.1, O2).
  void set_compact_at_for_tests(size_t bytes) { compact_at_ = bytes; }
  [[nodiscard]] size_t compactions_for_tests() const { return compactions_; }
  [[nodiscard]] size_t midbuffer_insertions_for_tests() const { return midbuffer_; }
  [[nodiscard]] size_t written_for_tests() const { return written_; }

 private:
  // LA PORTE PRIVÉE UNIQUE DES DEUX INSERTIONS.
  // LE THÉORÈME : `at >= pos_` TOUJOURS. Aucun octet déjà consommé ne bouge,
  // donc aucune étendue source déjà remise au DOM ou à la liste d'affichage ne
  // devient fausse.
  // ⚠️ ET IL N'Y A PAS DE GARDE `if (at < pos_)` : elle n'aurait AUCUN
  // producteur. append() vise buf_.size() ; write_at_insertion_point() vise un
  // point poussé à pos_ et qui ne fait qu'avancer, et rien ne consomme entre
  // un push et son pop (pump() n'est jamais réentrée, §4.5). Une garde que
  // rien ne discrimine se DÉCLARE, elle ne s'écrit pas.
  // Cas : web_html_input_stream_an_insertion_never_moves_a_consumed_byte
  void insert_at(size_t at, std::string_view utf8);

  // COMPACTION au-delà de compact_at_.
  // ⚠️ TROIS CHOSES DOIVENT ÊTRE REBASÉES, PAS UNE. `pos_` (c'est LE défaut
  // connu de FrameReader::compact(), common/framing.cpp:24 et :43), MAIS AUSSI
  // `base_` -- pour que pos() continue de rendre un décalage DOCUMENT -- ET
  // chaque entrée de insertion_points_.
  void compact();

  static constexpr size_t kCompactAt = 64u * 1024u;

  // LA MARGE DE RECONSOMMATION, ET SA TAILLE EST CALCULÉE, PAS CHOISIE.
  // « Reconsume in state X » ne recule jamais que d'UN octet ; le seul autre
  // retour en arrière du tokeniseur est le flush du « temporary buffer » d'une
  // référence de caractères, borné par le plus long nom de la table --
  // `CounterClockwiseContourIntegral;`, 32 octets (tâche 5). 64 couvre les
  // deux avec le double de marge. Compacter jusqu'à `pos_` EXACTEMENT rendrait
  // unconsume(1) impossible juste après un next().
  static constexpr size_t kUnconsumeMargin = 64;

  std::string buf_;
  size_t pos_ = 0;                          // curseur DANS buf_
  size_t base_ = 0;                         // décalage document de buf_[0]
  size_t written_ = 0;
  size_t compact_at_ = kCompactAt;
  size_t compactions_ = 0;
  size_t midbuffer_ = 0;                    // la statistique d'O2
  std::vector<size_t> insertion_points_;    // indices DANS buf_
  bool closed_ = false;
};

}  // namespace sshos::web::html
