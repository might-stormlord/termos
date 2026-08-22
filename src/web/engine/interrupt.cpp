#include "web/engine/interrupt.hpp"

namespace sshos::web {

Interrupt::Interrupt(Source src) : src_(std::move(src)) {}

void Interrupt::poll() {
  // SANS SOURCE, ne consulte jamais et ne s'arrête jamais -- c'est le
  // défaut sûr décrit dans l'en-tête, et ce garde doit précéder tout
  // incrémentement : appeler une Source vide lèverait std::bad_function_call.
  if (!src_) return;

  if (++ops_ < kPollInterval) return;
  ops_ = 0;
  ++polls_;

  // La pompe et le drapeau ne font pas le même travail (voir l'en-tête de
  // request_stop()) : un « faux » rendu par la source ne doit JAMAIS
  // redescendre un arrêt déjà armé par request_stop() ou par un appel
  // précédent -- d'où le if, jamais une affectation directe.
  if (src_()) stopped_ = true;
}

void Interrupt::reset() {
  stopped_ = false;
  ops_ = 0;
}

}  // namespace sshos::web
