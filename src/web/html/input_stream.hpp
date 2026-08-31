#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace sshos::web::html {

// LE FLUX D'ENTRÉE DU TOKENISEUR, ET LE SEUL ÉTAT QUE CELUI-CI EN GARDE : UN
// `size_t`. Jamais un pointeur, jamais un itérateur, jamais un string_view --
// c'est CETTE contrainte, et elle seule, qui rendra document.write() possible
// au J3 sans réécrire les 77 états.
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
// ⚠️ CE QUI MANQUE ICI EST LA TÂCHE 4, ET IL FAUT LE LIRE COMME UN CONTRAT :
// write_at_insertion_point(), push/pop_insertion_point(), has_insertion_point(),
// insert_at(), la COMPACTION (et ses TROIS rebasages : pos_, base_ ET chaque
// entrée de insertion_points_), kMaxWrittenBytes et `written_`. Tant qu'il n'y
// a pas de compaction, `pos()` rend un décalage document PARCE QUE l'indice
// dans le tampon EST le décalage document -- la tâche 4 pose `base_` et cette
// phrase cesse d'être vraie. C'est aussi pourquoi elle porte O1, O2 et O3.
class InputStream {
 public:
  // AJOUTE DES OCTETS À LA FIN. Porte du Loader au J2, du réseau au J5a.
  void append(std::string_view utf8) { buf_.append(utf8); }

  void close() { closed_ = true; }                 // plus rien ne viendra
  [[nodiscard]] bool closed() const { return closed_; }

  [[nodiscard]] int next() {                       // consomme un octet, -1 si épuisé
    if (pos_ >= buf_.size()) return -1;
    return static_cast<unsigned char>(buf_[pos_++]);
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
  // de cette tâche ne l'appelle JAMAIS. Il « reconsomme » comme la norme le
  // dit -- en NE consommant pas : il lit par `peek()` et n'avance qu'une fois
  // l'état choisi, donc il n'a jamais à revenir en arrière. Le premier
  // appelant de production est la RÉFÉRENCE DE CARACTÈRE (`&amp` sans point-
  // virgule oblige à rendre les octets déjà lus), TÂCHE 5. Elle est livrée ici
  // parce que `pos_` est le seul état du flux et que le sens de « revenir en
  // arrière » se décide avec lui, pas après. CE COMMENTAIRE DOIT ÊTRE RETIRÉ à
  // la tâche 5.
  void unconsume(size_t n = 1) { pos_ -= (n < pos_ ? n : pos_); }

  [[nodiscard]] size_t pos() const { return pos_; }  // décalage DOCUMENT

 private:
  std::string buf_;
  size_t pos_ = 0;
  bool closed_ = false;
};

}  // namespace sshos::web::html
