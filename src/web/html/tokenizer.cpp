#include "web/html/tokenizer.hpp"

#include <utility>

#include "common/utf8.hpp"

namespace sshos::web::html {
namespace {

bool is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r'; }
bool is_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
char lower(int c) { return static_cast<char>((c >= 'A' && c <= 'Z') ? c + 32 : c); }

size_t nominal_length(int lead) {
  const auto b = static_cast<unsigned>(lead);
  if (b < 0x80) return 1;
  if ((b & 0xE0) == 0xC0) return 2;
  if ((b & 0xF0) == 0xE0) return 3;
  if ((b & 0xF8) == 0xF0) return 4;
  return 1;  // continuation isolée : un octet, un U+FFFD
}

// LE PREMIER GAGNE (règle du doublon WHATWG), et les noms vides sont jetés.
void dedupe(std::vector<Attribute>& attrs) {
  std::vector<Attribute> gardes;
  for (Attribute& a : attrs) {
    if (a.name.empty()) continue;
    bool deja = false;
    for (const Attribute& g : gardes) {
      if (g.name == a.name) { deja = true; break; }
    }
    if (!deja) gardes.push_back(std::move(a));
  }
  attrs = std::move(gardes);
}

}  // namespace

int Tokenizer::consume(Interrupt& in) {
  const int c = in_.next();
  // ⚠️ LE SEUL POINT DE CONSULTATION DE TOUT LE FICHIER, ET IL EST PAR OCTET
  // CONSOMMÉ. Le déplacer dans next() (une fois par jeton) rendrait
  // ininterruptibles exactement les états qui avalent le plus d'octets sans
  // rien émettre.
  if (c >= 0) in.poll();
  return c;
}

std::string& Tokenizer::tag_name() {
  if (auto* s = std::get_if<StartTagToken>(&*current_)) return s->name;
  return std::get<EndTagToken>(*current_).name;
}

// nullptr SUR UNE BALISE FERMANTE : ses attributs sont une erreur d'analyse, et
// la norme elle-même les JETTE (§14.1). Les stocker pour ne jamais les lire
// serait de la mémoire en écriture seule.
std::vector<Attribute>* Tokenizer::attrs() {
  if (auto* s = std::get_if<StartTagToken>(&*current_)) return &s->attrs;
  return nullptr;
}

Yield Tokenizer::finish_tag(Token& out) {
  state_ = TokState::Data;
  if (auto* s = std::get_if<StartTagToken>(&*current_)) {
    s->end = in_.pos();
    dedupe(s->attrs);
  } else {
    std::get<EndTagToken>(*current_).end = in_.pos();
  }
  out = std::move(*current_);
  current_.reset();
  return Yield::Token;
}

Yield Tokenizer::at_eof(Token& out) {
  // LE JETON PARTIEL EST JETÉ, PAS ÉMIS : une balise coupée par la fin du
  // document est une erreur d'analyse, et la norme jette le jeton. Le document
  // se termine PROPREMENT, sur un arbre tronqué.
  done_ = true;
  current_.reset();
  out = EofToken{in_.pos(), in_.pos()};
  return Yield::Token;
}

Yield Tokenizer::next(Token& out, Interrupt& in) {
  if (done_) return Yield::Done;
  for (;;) {
    // L'ÉTAT RESTE REPRENABLE, TEL QUEL : rien n'a été consommé depuis le
    // dernier octet, et le jeton partiel vit dans current_.
    if (in.stopped()) return Yield::Interrupted;

    const int c = in_.peek();
    // ⚠️ closed() EST LU ICI, ET C'EST LE POINT LE PLUS FACILE À RATER DE TOUT
    // LE FICHIER : -1 ne veut pas dire « fin du document », il veut dire « pas
    // encore ». Sans cette ligne, une balise à cheval sur deux tranches serait
    // vue comme une fin de document -- et le défaut ne se verrait QUE sur
    // certains découpages.
    if (c < 0 && !in_.closed()) return Yield::NeedInput;
    const bool fin = (c < 0);

    switch (state_) {
      case TokState::Data: {
        if (fin) return at_eof(out);
        if (c == '<') {
          token_offset_ = in_.pos();
          (void)consume(in);
          state_ = TokState::TagOpen;
          break;
        }
        const size_t off = in_.pos();
        const size_t besoin = nominal_length(c);
        std::string sequence;
        for (size_t k = 0; k < besoin; ++k) {
          const int b = in_.peek(k);
          if (b < 0) break;
          sequence += static_cast<char>(b);
        }
        // MÊME LECTURE DE closed() : une séquence UTF-8 coupée par une
        // frontière de tranche n'est PAS une séquence tronquée.
        if (sequence.size() < besoin && !in_.closed()) return Yield::NeedInput;
        char32_t cp = 0;
        const size_t used = utf8_decode(sequence, 0, cp);
        for (size_t k = 0; k < used; ++k) (void)consume(in);
        out = CharacterToken{cp, off, in_.pos()};
        return Yield::Token;
      }

      case TokState::TagOpen: {
        if (fin) {
          state_ = TokState::Data;
          out = CharacterToken{U'<', token_offset_, in_.pos()};
          return Yield::Token;
        }
        if (c == '/') {
          (void)consume(in);
          state_ = TokState::EndTagOpen;
          break;
        }
        if (is_alpha(c)) {  // RECONSOMMÉ dans TagName, comme la norme
          StartTagToken s;
          s.offset = token_offset_;
          current_ = Token(std::move(s));
          state_ = TokState::TagName;
          break;
        }
        if (c == '!') {
          (void)consume(in);
          state_ = TokState::BogusComment;
          break;
        }
        state_ = TokState::Data;
        out = CharacterToken{U'<', token_offset_, in_.pos()};
        return Yield::Token;
      }

      case TokState::EndTagOpen: {
        if (fin) {
          state_ = TokState::Data;
          out = CharacterToken{U'<', token_offset_, in_.pos()};
          return Yield::Token;
        }
        if (is_alpha(c)) {
          EndTagToken e;
          e.offset = token_offset_;
          current_ = Token(std::move(e));
          state_ = TokState::TagName;
          break;
        }
        if (c == '>') {  // `</>` : rien n'est émis, la norme fait de même
          (void)consume(in);
          state_ = TokState::Data;
          break;
        }
        state_ = TokState::BogusComment;
        break;
      }

      case TokState::TagName: {
        if (fin) return at_eof(out);
        (void)consume(in);
        if (is_space(c)) { state_ = TokState::BeforeAttributeName; break; }
        if (c == '/') { state_ = TokState::SelfClosingStartTag; break; }
        if (c == '>') return finish_tag(out);
        tag_name() += lower(c);
        break;
      }

      case TokState::BeforeAttributeName: {
        if (fin) return at_eof(out);
        if (is_space(c)) { (void)consume(in); break; }
        if (c == '/') { (void)consume(in); state_ = TokState::SelfClosingStartTag; break; }
        if (c == '>') { (void)consume(in); return finish_tag(out); }
        if (auto* a = attrs()) a->push_back(Attribute{});
        state_ = TokState::AttributeName;
        break;
      }

      case TokState::AttributeName: {
        if (fin) return at_eof(out);
        if (is_space(c) || c == '/' || c == '>') {  // RECONSOMMÉ
          state_ = TokState::AfterAttributeName;
          break;
        }
        (void)consume(in);
        if (c == '=') { state_ = TokState::BeforeAttributeValue; break; }
        if (auto* a = attrs(); a != nullptr && !a->empty()) a->back().name += lower(c);
        break;
      }

      case TokState::AfterAttributeName: {
        if (fin) return at_eof(out);
        if (is_space(c)) { (void)consume(in); break; }
        if (c == '=') { (void)consume(in); state_ = TokState::BeforeAttributeValue; break; }
        if (c == '/') { (void)consume(in); state_ = TokState::SelfClosingStartTag; break; }
        if (c == '>') { (void)consume(in); return finish_tag(out); }
        if (auto* a = attrs()) a->push_back(Attribute{});
        state_ = TokState::AttributeName;
        break;
      }

      case TokState::BeforeAttributeValue: {
        if (fin) return at_eof(out);
        if (is_space(c)) { (void)consume(in); break; }
        if (c == '"') { (void)consume(in); state_ = TokState::AttributeValueDoubleQuoted; break; }
        if (c == '\'') { (void)consume(in); state_ = TokState::AttributeValueSingleQuoted; break; }
        if (c == '>') { (void)consume(in); return finish_tag(out); }
        state_ = TokState::AttributeValueUnquoted;
        break;
      }

      case TokState::AttributeValueDoubleQuoted:
      case TokState::AttributeValueSingleQuoted: {
        if (fin) return at_eof(out);
        const int guillemet = (state_ == TokState::AttributeValueDoubleQuoted) ? '"' : '\'';
        (void)consume(in);
        if (c == guillemet) { state_ = TokState::AfterAttributeValueQuoted; break; }
        if (auto* a = attrs(); a != nullptr && !a->empty()) {
          a->back().value += static_cast<char>(c);
        }
        break;
      }

      case TokState::AttributeValueUnquoted: {
        if (fin) return at_eof(out);
        if (is_space(c)) { (void)consume(in); state_ = TokState::BeforeAttributeName; break; }
        if (c == '>') { (void)consume(in); return finish_tag(out); }
        (void)consume(in);
        if (auto* a = attrs(); a != nullptr && !a->empty()) {
          a->back().value += static_cast<char>(c);
        }
        break;
      }

      case TokState::AfterAttributeValueQuoted: {
        if (fin) return at_eof(out);
        if (is_space(c)) { (void)consume(in); state_ = TokState::BeforeAttributeName; break; }
        if (c == '/') { (void)consume(in); state_ = TokState::SelfClosingStartTag; break; }
        if (c == '>') { (void)consume(in); return finish_tag(out); }
        state_ = TokState::BeforeAttributeName;  // RECONSOMMÉ
        break;
      }

      case TokState::SelfClosingStartTag: {
        if (fin) return at_eof(out);
        if (c == '>') {
          (void)consume(in);
          if (auto* s = std::get_if<StartTagToken>(&*current_)) s->self_closing = true;
          return finish_tag(out);
        }
        state_ = TokState::BeforeAttributeName;  // RECONSOMMÉ
        break;
      }

      case TokState::BogusComment: {
        // AVALÉ SANS JETON JUSQU'À LA TÂCHE 6 : `<!DOCTYPE html>` et `<!--x-->`
        // disparaissent au lieu de sortir en texte à l'écran. La tâche 6 pose
        // CommentToken et DoctypeToken ICI, et ce commentaire disparaît avec.
        if (fin) return at_eof(out);
        (void)consume(in);
        if (c == '>') state_ = TokState::Data;
        break;
      }
    }
  }
}

}  // namespace sshos::web::html
