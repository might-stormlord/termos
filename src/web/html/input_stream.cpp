#include "web/html/input_stream.hpp"

namespace sshos::web::html {

void InputStream::append(std::string_view utf8) {
  if (closed_) return;                  // close() dit « plus rien ne viendra »
  insert_at(buf_.size(), utf8);
}

void InputStream::insert_at(size_t at, std::string_view utf8) {
  if (utf8.empty()) return;
  // LA STATISTIQUE D'O2, ET C'EST UNE PARADE MÉCANIQUE, PAS UNE MÉTRIQUE.
  // Une insertion qui tombe toujours à buf_.size() est un `append` NU : jamais
  // un memmove de queue, jamais un rebasage. Le fuzzeur la rapporte, et un lot
  // où elle reste à zéro ÉCHOUE.
  if (at < buf_.size()) ++midbuffer_;
  buf_.insert(at, utf8);
  // ⚠️ `>=` ET NON `>`, ET C'EST LA LOI D'ORDRE : le point d'insertion vaut
  // exactement `at`, il doit avancer de utf8.size() pour que le write SUIVANT
  // tombe DERRIÈRE celui-ci. C'est la faute que deux des trois conceptions ont
  // commise en insérant à pos_ sans avancer.
  // ⚠️ CONSÉQUENCE POUR UN append() : un point d'insertion posé exactement à
  // buf_.size() avancerait aussi. Ce cas n'a AUCUN producteur au J2 ni au J3 --
  // les branches NeedInput et AwaitingScript de HtmlPage::layout() (§7.6) sont
  // mutuellement exclusives, donc rien n'appende pendant qu'un script tourne.
  // Au J5a, quand les tranches viendront de la socket, c'est ICI qu'il faudra
  // distinguer les deux règles, et le cas qui l'exigera est
  // « un octet arrive du réseau pendant qu'un script écrit ».
  for (size_t& ip : insertion_points_) {
    if (ip >= at) ip += utf8.size();
  }
  // ⚠️ ET LA COMPACTION EST ICI AUSSI, PAS SEULEMENT DANS next(), ET CE N'EST
  // PAS UNE PRÉCAUTION : document.write() est le SECOND chemin de croissance
  // non bornée du tampon (kMaxWrittenBytes vaut 8 Mio), et c'est le SEUL
  // chemin où une compaction peut survenir pendant qu'un point d'insertion est
  // VIVANT -- donc le seul qui exerce le rebasage (3). Un script qui écrit
  // deux fois à 100 000 octets du début compacte entre ses deux écritures ;
  // sans le rebasage, la seconde atterrit `drop` octets trop loin.
  // Cas : web_html_input_stream_compaction_rebases_a_live_insertion_point
  compact();
}

dom::WriteOutcome InputStream::write_at_insertion_point(std::string_view utf8) {
  if (insertion_points_.empty()) return dom::WriteOutcome::NoInsertionPoint;
  if (written_ + utf8.size() > kMaxWrittenBytes) return dom::WriteOutcome::Quota;
  written_ += utf8.size();
  insert_at(insertion_points_.back(), utf8);   // insert_at fait AVANCER le point
  return dom::WriteOutcome::Written;
}

void InputStream::push_insertion_point() { insertion_points_.push_back(pos_); }

void InputStream::pop_insertion_point() {
  // ⚠️ GARDE NON DISCRIMINÉE, ET DÉCLARÉE TELLE (rapport de la tâche 4, G12) :
  // AUCUN cas ne tombe quand on la retire, et il ne doit pas y en avoir. Un pop
  // sans push serait un défaut de HtmlParser -- le seul appelant de production
  // sera resume_after_script() (tâche 9), appelé sur TOUS les chemins de sortie
  // du script en face d'un push unique -- pas une entrée à valider ici. Elle
  // n'est pas là pour valider : elle est là parce que `pop_back()` sur un
  // vector vide est un COMPORTEMENT INDÉFINI, et qu'un no-op silencieux vaut
  // mieux qu'une corruption silencieuse. Un cas qui appellerait pop sur une
  // pile vide serait exactement le test complaisant que le §16.3 interdit.
  if (!insertion_points_.empty()) insertion_points_.pop_back();
}

bool InputStream::has_insertion_point() const { return !insertion_points_.empty(); }

void InputStream::compact() {
  // ⚠️ `<=` PLUTÔT QUE `<` SUR LE SEUIL EST UNE ÉQUIVALENCE DÉCLARÉE (campagne
  // de mutation de la tâche 4, M17, seule survivante sur 23) : le seuil est une
  // POLITIQUE DE MÉMOIRE, pas un contrat, et déclencher la compaction un octet
  // plus tôt ou plus tard n'est observable par rien. Un cas qui distinguerait
  // les deux GÈLERAIT la constante dans un contrat -- c'est exactement le test
  // complaisant que le §16.3 interdit.
  // ⚠️ LE SECOND TERME, LUI, N'EST PAS UNE POLITIQUE : sans lui,
  // `pos_ - kUnconsumeMargin` déborde par en dessous dès qu'un appelant abaisse
  // le seuil sous la marge. Cas : la branche `compact_at = 16` de
  // web_html_oracle_o1_the_token_stream_ignores_compaction.
  if (pos_ <= compact_at_ || pos_ <= kUnconsumeMargin) return;
  const size_t drop = pos_ - kUnconsumeMargin;
  buf_.erase(0, drop);
  pos_ -= drop;                                       // (1)
  base_ += drop;                                      // (2)
  // (3) -- ET `ip >= pos_ > drop` EST L'INVARIANT QUI REND CETTE SOUSTRACTION
  // SÛRE : un point d'insertion naît à `pos_` et ne fait qu'avancer, et rien
  // ne consomme entre son push et son pop (§4.5). Le jour où quelque chose
  // consommerait pendant qu'un point est vivant, cette ligne déborderait --
  // c'est pourquoi l'invariant est écrit en toutes lettres dans l'en-tête
  // plutôt que supposé ici.
  for (size_t& ip : insertion_points_) ip -= drop;
  ++compactions_;
}

}  // namespace sshos::web::html
