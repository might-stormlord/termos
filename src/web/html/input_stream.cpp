#include "web/html/input_stream.hpp"

#include <cassert>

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
  // ⚠️ LA COMPACTION EST ICI AUSSI, ET LA JUSTIFICATION ÉCRITE AU PREMIER JET
  // ÉTAIT MÉCANIQUEMENT FAUSSE : elle disait que document.write() est un chemin
  // de croissance non bornée que cette ligne bornerait. Elle ne borne rien.
  // `compact()` est gardée par `pos_`, pas par `buf_.size()` ; une écriture fait
  // grossir `buf_` sans toucher à `pos_`, donc elle ne crée AUCUN octet mort à
  // récupérer. La seule chose que cette ligne peut jeter, ce sont des octets
  // déjà consommés -- exactement ceux que le prochain `next()` aurait jetés.
  //
  // ELLE EXISTE POUR UNE AUTRE RAISON, ET C'EST LA SEULE : elle est le SEUL
  // point du programme où une compaction peut coïncider avec un point
  // d'insertion VIVANT, donc le seul qui exerce le rebasage (3). Après un
  // `next()` on a toujours `pos_ <= max(compact_at_, kUnconsumeMargin)`, donc
  // seul un seuil qui BAISSE entre deux écritures fait franchir la borne.
  //
  // ⚠️ ORPHELINE DÉCLARÉE, ET C'EST UNE ORPHELINE D'UN GENRE PARTICULIER : au
  // J2 elle n'est atteignable que sous `set_compact_at_for_tests()`, mesuré
  // (un seul déclenchement sur les 1 697 cas du premier jet). Son producteur de
  // production est le J3/J5a -- un script qui écrit pendant que le seuil de
  // production est franchi. RETIRER CE PARAGRAPHE quand ce producteur existe.
  // Cas : web_html_input_stream_compaction_rebases_a_live_insertion_point,
  //       web_html_oracle_o2_a_compaction_between_two_writes_rebases_the_insertion_point,
  //       web_html_oracle_o3_the_spans_partition_the_document_under_insertion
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
  // ⚠️ GARDE CONTRACTUELLE, ET ELLE EST DISCRIMINÉE -- la déclarer « non
  // discriminée » était une affirmation falsifiable et fausse, corrigée au tour
  // de revue 1. `pop_back()` sur un vector vide décrémente `_M_finish` sous
  // `_M_start` : `empty()` devient faux, `size()` devient énorme, et la lecture
  // suivante SEGFAUTE. Mesuré en Release, garde retirée, en trois lignes.
  // `pop_insertion_point()` est PUBLIQUE et n'énonce aucune précondition : le
  // code choisit donc de TOLÉRER le pop orphelin, en silence et sans dégât, et
  // ce choix-là se teste comme n'importe quel contrat.
  // Cas : web_html_input_stream_a_pop_without_a_push_is_a_no_op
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
  for (size_t& ip : insertion_points_) {
    // L'ÉNONCÉ EXÉCUTABLE DU THÉORÈME, ET IL COÛTE ZÉRO EN RELEASE (-DNDEBUG).
    // Sans lui, violer `ip >= pos_` fait déborder la soustraction EN SILENCE
    // ici, et l'abandon n'arrive qu'à l'écriture suivante, sous la forme d'un
    // `basic_string::replace: __pos (which is 18446744073709551391)`
    // incompréhensible. Avec lui, la violation est nommée là où elle naît.
    assert(ip >= pos_ && "theoreme de stabilite : un point d'insertion vivant "
                         "ne passe jamais derriere pos_");
    // ⚠️ ET LA SOUSTRACTION SATURE, PARCE QUE L'`assert` N'EXISTE PAS DANS LE
    // BINAIRE LIVRÉ. `CMAKE_CXX_FLAGS_RELEASE` porte `-DNDEBUG` : en Release,
    // le théorème n'était gardé par RIEN, `ip -= drop` débordait EN SILENCE,
    // et l'abandon arrivait trois appels plus loin sous la forme d'un
    // `basic_string::replace: __pos (which is 18446744073709551480)` que rien
    // n'attrape dans web/engine -- le moteur `terminate()`. Reproduit par la
    // revue finale avec les SEULES méthodes publiques (`set_compact_at_for_
    // tests` + `push_insertion_point` + 200 `next()` + `write_at_insertion_
    // point`), compilé exactement comme build-release.
    //
    // ⚠️ C'EST LA MÊME DOCTRINE QUE `peek()` (« comparer par SOUSTRACTION du
    // côté sûr, jamais par addition ») ET QUE `unconsume()` : les deux
    // saturent déjà, ce troisième calcul était le seul qui ne le faisait pas.
    // Et l'asymétrie était nommable : `pop_insertion_point()` a délibérément
    // choisi de TOLÉRER le mauvais usage d'une méthode publique sans
    // précondition ; `next()` faisait le choix inverse, sans le dire, et
    // seulement dans le binaire livré.
    //
    // L'`assert` reste AU-DESSUS : en Debug la violation est toujours nommée
    // LÀ OÙ ELLE NAÎT. La saturation ne masque donc rien, elle borne le dégât
    // du binaire qui n'a pas d'assert.
    ip -= (ip >= drop ? drop : ip);
  }
  ++compactions_;
}

}  // namespace sshos::web::html
