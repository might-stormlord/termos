#include "web/html/input_stream.hpp"
#include "web/html/parser.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "common/utf8.hpp"
#include "harness.hpp"
#include "html_oracles.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/interrupt.hpp"
#include "web/html/entities.hpp"
#include "web/html/tokenizer.hpp"
#include "web/html/tree_builder.hpp"
#include "web/text/sniff.hpp"

using namespace sshos::web;
using namespace sshos::web::html;

TEST(web_html_input_stream_reads_bytes_and_tracks_the_document_offset) {
  InputStream s;
  s.append("ab");
  CHECK_EQ(s.pos(), size_t(0));
  CHECK_EQ(s.peek(), 'a');
  CHECK_EQ(s.peek(1), 'b');
  CHECK_EQ(s.pos(), size_t(0));   // peek NE CONSOMME PAS
  CHECK_EQ(s.next(), 'a');
  CHECK_EQ(s.pos(), size_t(1));
  s.append("c");                  // ajouter PENDANT la lecture est le cas normal
  CHECK_EQ(s.next(), 'b');
  CHECK_EQ(s.next(), 'c');
  CHECK_EQ(s.pos(), size_t(3));

  // ⚠️ -1 NE VEUT PAS DIRE « fin du document » : il faut lire closed() pour
  // trancher. Un tokeniseur qui ne le fait pas ÉCHOUE TOUTE COMPARAISON
  // MULTI-OCTETS À UNE FRONTIÈRE DE TRANCHE -- LE défaut classique d'un
  // tokeniseur reprenable.
  CHECK_EQ(s.next(), -1);
  CHECK_EQ(s.peek(), -1);
  CHECK(!s.closed());
  s.close();
  CHECK(s.closed());
  CHECK_EQ(s.peek(), -1);
  s.close();                      // idempotent : HtmlPage y passe une seule
  CHECK(s.closed());              // fois, mais rien ne doit dépendre de ça
}

TEST(web_html_input_stream_unconsume_walks_back_and_never_past_zero) {
  InputStream s;
  s.append("<div>");
  CHECK_EQ(s.next(), '<');
  CHECK_EQ(s.next(), 'd');
  s.unconsume(2);                 // « reconsume in state X »
  CHECK_EQ(s.pos(), size_t(0));
  CHECK_EQ(s.next(), '<');
  s.unconsume();                  // par défaut : un seul octet
  CHECK_EQ(s.pos(), size_t(0));
  s.unconsume(999);               // NE PASSE JAMAIS SOUS ZÉRO : un pos_ qui
  CHECK_EQ(s.pos(), size_t(0));   // déborde par le bas indexerait n'importe où
  CHECK_EQ(s.peek(4), '>');
  CHECK_EQ(s.peek(5), -1);
  CHECK_EQ(s.peek(100000), -1);   // ni lecture hors bornes, ni débordement
}

namespace {

// UNE FORME LISIBLE D'UN JETON, et c'est l'oracle de tout ce fichier : elle
// écrit le flux tel qu'un humain le lit, donc une différence de découpage se
// voit sur une chaîne, pas sur une structure.
std::string show_token(const Token& t) {
  // ⚠️ SIX BRANCHES DÉSORMAIS -- QUATRE JUSQU'À LA TÂCHE 5. Sans les deux
  // premières, un DoctypeToken ou un CommentToken réel (les jetons que cette
  // tâche fait naître) tombaient dans le `return "EOF";` du bas -- même défaut
  // que le `std::get_if` implicite de `TreeBuilder::accept()`, mais CELUI-CI
  // cassait deux cas déjà commités (`…swallows_a_doctype…`, dont le nom même
  // est devenu faux) au lieu de rester une branche morte invisible.
  if (const auto* d = std::get_if<DoctypeToken>(&t)) {
    return "<!DOCTYPE " + d->name + (d->force_quirks ? " QUIRKS" : "") + ">";
  }
  if (const auto* cm = std::get_if<CommentToken>(&t)) return "<!--" + cm->data + "-->";
  if (const auto* s = std::get_if<StartTagToken>(&t)) {
    std::string out = "<" + s->name;
    for (const Attribute& a : s->attrs) out += " " + a.name + "=" + a.value;
    return out + (s->self_closing ? "/>" : ">");
  }
  if (const auto* e = std::get_if<EndTagToken>(&t)) return "</" + e->name + ">";
  if (const auto* c = std::get_if<CharacterToken>(&t)) {
    return "'" + sshos::encode_utf8(c->ch) + "'";
  }
  return "EOF";
}

// TIRE TOUT LE FLUX D'UN DOCUMENT DÉJÀ CLOS, EN UN SEUL BLOC. Rend les jetons
// mis en forme ET leurs étendues, séparément : l'oracle de partition (O3, à
// écrire pour de bon à la tâche 4) a besoin des secondes.
struct Flux {
  std::vector<std::string> jetons;
  std::vector<std::pair<size_t, size_t>> etendues;
};

Flux tokenize_all(const std::string& doc) {
  InputStream s;
  s.append(doc);
  s.close();
  Tokenizer tok(s);
  Interrupt in;
  Flux f;
  for (;;) {
    Token t;
    const Yield y = tok.next(t, in);
    if (y == Yield::Done) break;
    if (y == Yield::NeedInput) {
      f.jetons.push_back("!NEEDINPUT");   // impossible sur un flux clos
      break;
    }
    if (y == Yield::Interrupted) {
      f.jetons.push_back("!INTERRUPTED");
      break;
    }
    f.jetons.push_back(show_token(t));
    const auto bornes = std::visit([](const auto& x) { return std::make_pair(x.offset, x.end); }, t);
    f.etendues.push_back(bornes);
    if (std::holds_alternative<EofToken>(t)) break;
  }
  return f;
}

std::string joined(const std::vector<std::string>& v) {
  std::string out;
  for (const std::string& s : v) out += s + "|";
  return out;
}

}  // namespace

TEST(web_html_tokenizer_reads_tags_attributes_and_text) {
  const Flux f = tokenize_all("<p class=\"a b\" id=x data-v>Bon</p>");
  CHECK_EQ(joined(f.jetons),
           std::string("<p class=a b id=x data-v=>|'B'|'o'|'n'|</p>|EOF|"));
}

TEST(web_html_tokenizer_lowercases_names_and_keeps_the_first_duplicate) {
  // LA RÈGLE DU DOUBLON WHATWG : le PREMIER gagne. Elle est ici, dans le
  // tokeniseur, et pas dans le constructeur d'arbre -- c'est la norme, et
  // c'est aussi ce qui rend l'ordre des attributs observable et stable pour
  // element.attributes au J3.
  const Flux f = tokenize_all("<DIV Id=Un id=deux CLASS=g>x</DIV>");
  CHECK_EQ(joined(f.jetons), std::string("<div id=Un class=g>|'x'|</div>|EOF|"));
}

TEST(web_html_tokenizer_handles_the_four_shapes_of_attribute_value) {
  const Flux f = tokenize_all("<a href='/x' t=\"y\" u=z v />");
  CHECK_EQ(joined(f.jetons), std::string("<a href=/x t=y u=z v=/>|EOF|"));
}

TEST(web_html_tokenizer_reads_a_form_feed_as_whitespace) {
  // ⚠️ RENOMMÉ ET LA PREMIÈRE MOITIÉ REVUE À LA TÂCHE 5 : « un attribut sans
  // nom est jeté » décrivait le tokeniseur RÉDUIT des tâches 2/4, qui traitait
  // `=` comme un simple séparateur nom/valeur -- une simplification DÉLIBÉRÉE
  // du « constat I3 de la revue » de l'époque, mais PAS la norme. Le
  // tokeniseur COMPLET (cette tâche) suit le WHATWG à la lettre : « before
  // attribute name state », `=` -- « Start a new attribute … Set that
  // attribute's name to the current input character » -- le `=` devient le
  // PREMIER caractère du NOM, jamais un séparateur, et `"`/`x`/`"` s'y
  // ajoutent ensuite (« attribute name state » les traite comme n'importe
  // quel caractère, erreur d'analyse ou pas). `<p ="x">` produit donc un
  // attribut RÉEL nommé `="x"`, jamais jeté -- et plus aucun attribut ne peut
  // avoir un nom vide avec cette machine (BeforeAttributeName ne pousse
  // jamais d'Attribute sans RECONSOMMER un caractère qui finira par s'y
  // ajouter), donc `finish_tag()` n'a plus besoin du garde `if
  // (a.name.empty()) continue;` que `dedupe()` portait -- il a été RETIRÉ
  // avec cette tâche, pas oublié.
  const Flux f = tokenize_all("<p =\"x\" id=vrai>t</p>");
  CHECK_EQ(joined(f.jetons), std::string("<p =\"x\"= id=vrai>|'t'|</p>|EOF|"));

  // LE SAUT DE PAGE EST UN BLANC POUR LA NORME, au même titre que l'espace et
  // la tabulation. Sans `'\f'` dans `ws()`, il est avalé DANS le nom de
  // l'attribut qui suit, et `<a\fhref=x>` produit un attribut nommé « \fhref »
  // -- illisible et invisible.
  const Flux g = tokenize_all("<a\fhref=x\fy=1>z</a>");
  CHECK_EQ(joined(g.jetons), std::string("<a href=x y=1>|'z'|</a>|EOF|"));
}

TEST(web_html_tokenizer_emits_one_token_per_code_point_not_per_byte) {
  // UN POINT DE CODE PAR JETON, comme le dit le WHATWG, JAMAIS une plage. Une
  // plage rendrait le flux SENSIBLE AU DÉCOUPAGE des append() et tuerait
  // l'oracle d'ordonnancement, qui est le plus précieux des cinq. Et « é »
  // fait DEUX octets : un tokeniseur qui compte les octets émettrait deux
  // jetons de remplacement.
  const Flux f = tokenize_all("é€");
  CHECK_EQ(joined(f.jetons), std::string("'é'|'€'|EOF|"));
  CHECK_EQ(f.etendues.size(), size_t(3));
  // ⚠️ CHAMP PAR CHAMP, ET PAS `CHECK_EQ(f.etendues[0], std::make_pair(...))` :
  // `show()` fait `os << v` et std::pair n'a pas d'operator<< -- même défaut
  // que sur un `enum class`, et même règle (« Décisions transverses », point 1).
  // Sur des size_t, CHECK_EQ imprime les deux valeurs, ce qui est tout l'intérêt.
  CHECK_EQ(f.etendues[0].first, size_t(0));
  CHECK_EQ(f.etendues[0].second, size_t(2));
  CHECK_EQ(f.etendues[1].first, size_t(2));
  CHECK_EQ(f.etendues[1].second, size_t(5));
}

TEST(web_html_tokenizer_partitions_the_source_exactly) {
  // L'ORACLE DE PARTITION (O3), DANS SA FORME LA PLUS PAUVRE -- la tâche 4
  // l'écrit pour de bon, avec la compaction et l'insertion. Ici il tient déjà,
  // et c'est LUI qui rend les décalages dignes de confiance pour
  // text_in_range() : la concaténation des étendues est exactement [0, taille).
  const std::string doc = "<p id=x>Salut é</p><b>2</b>";
  const Flux f = tokenize_all(doc);
  REQUIRE(!f.etendues.empty());
  CHECK_EQ(f.etendues.front().first, size_t(0));
  for (size_t i = 0; i + 1 < f.etendues.size(); ++i) {
    CHECK_EQ(f.etendues[i].second, f.etendues[i + 1].first);
  }
  CHECK_EQ(f.etendues.back().second, doc.size());
}

TEST(web_html_tokenizer_produces_a_real_doctype_token) {
  // ⚠️ RENOMMÉ ET REVU À LA TÂCHE 5 : jusqu'ici le DOCTYPE était AVALÉ SANS
  // JETON (`BogusComment`, privé de son jeton) -- un bouchon assumé en
  // attendant les sept transitions de récupération de cette tâche. Elles
  // existent désormais : `<!DOCTYPE html>` produit un DoctypeToken RÉEL, et
  // c'est ce que ce cas vérifie maintenant. Un fichier .html ordinaire
  // commence par un DOCTYPE ; le constructeur d'arbre (tâche 6) est celui qui
  // décidera de ne rien en peindre, pas le tokeniseur.
  const Flux f = tokenize_all("<!DOCTYPE html>\n<p>a</p>");
  CHECK_EQ(joined(f.jetons), std::string("<!DOCTYPE html>|'\n'|<p>|'a'|</p>|EOF|"));
}

TEST(web_html_tokenizer_treats_a_lone_less_than_as_text) {
  const Flux f = tokenize_all("a < b");
  CHECK_EQ(joined(f.jetons), std::string("'a'|' '|'<'|' '|'b'|EOF|"));
}

namespace {

// TIRE LE FLUX EN ALIMENTANT PAR TRANCHES DE `taille`, exactement comme
// HtmlPage le fera avec kFeedSlice. C'est la forme la plus pauvre de l'oracle
// d'ordonnancement (O1) -- la tâche 4 l'écrit pour de bon, avec ses trois axes
// croisés. Elle est ici parce qu'un tokeniseur suspendable INVENTE le défaut
// qu'elle attrape : de l'état laissé dans une variable locale à travers un
// `return`.
std::vector<std::string> tokenize_by_slices(const std::string& doc, size_t taille) {
  InputStream s;
  Tokenizer tok(s);
  Interrupt in;
  std::vector<std::string> out;
  size_t fed = 0;
  for (;;) {
    Token t;
    const Yield y = tok.next(t, in);
    if (y == Yield::Done) break;
    if (y == Yield::Interrupted) { out.push_back("!INTERRUPTED"); break; }
    if (y == Yield::NeedInput) {
      if (fed >= doc.size()) {
        s.close();
      } else {
        const size_t n = std::min(taille, doc.size() - fed);
        s.append(std::string_view(doc).substr(fed, n));
        fed += n;
      }
      continue;
    }
    out.push_back(show_token(t));
    if (std::holds_alternative<EofToken>(t)) break;
  }
  return out;
}

}  // namespace

TEST(web_html_tokenizer_yields_the_same_tokens_whatever_the_slicing) {
  // LE DOCUMENT EST CHOISI POUR QUE CHAQUE FRONTIÈRE MORDE : un nom de balise,
  // un nom d'attribut, une valeur entre guillemets, une séquence UTF-8 de deux
  // octets et une balise fermante tombent tour à tour à cheval selon la
  // tranche.
  const std::string doc =
      "<article data-id=\"42\" class='long nom'>Café très chaud</article><br/>";
  const std::vector<std::string> reference = tokenize_by_slices(doc, doc.size());
  CHECK(!reference.empty());
  // ⚠️ LA RÉFÉRENCE EST ANCRÉE HORS D'ELLE-MÊME, ET C'EST UN AJOUT AU CORPS DE
  // LA TÂCHE 2. Telle qu'écrite, la référence était `tokenize_by_slices(doc,
  // doc.size())` -- donc produite par LE MÊME chemin que les autres. Un défaut
  // qui casse TOUTES les tailles de tranche de la même façon (mesuré :
  // retirer `if (c < 0 && !in_.closed()) return Yield::NeedInput;` réduit
  // chaque flux à « EOF| », référence comprise) laissait le cas AU VERT. Le
  // flux d'un document clos d'avance, lui, ne passe pas par NeedInput : il
  // ancre la comparaison sur quelque chose que ce défaut-là ne peut pas
  // déplacer.
  CHECK_EQ(joined(reference), joined(tokenize_all(doc).jetons));
  for (size_t taille = 1; taille <= doc.size(); ++taille) {
    const std::vector<std::string> autre = tokenize_by_slices(doc, taille);
    CHECK_EQ(joined(autre), joined(reference));
  }
}

TEST(web_html_tokenizer_needs_input_instead_of_inventing_the_end_of_a_tag) {
  // ⚠️ LE DÉFAUT QUE CE CAS TUE : un tokeniseur qui lit `peek() == -1` comme
  // « fin du document » ferme la balise sur `<div cla` et produit un élément
  // `<cla>`. Il ne se voit QUE si la tranche coupe à l'intérieur d'une balise
  // -- donc jamais si le corps arrive d'un seul bloc, donc jamais au J1.
  InputStream s;
  Tokenizer tok(s);
  Interrupt in;
  s.append("<div cla");
  Token t;
  CHECK(tok.next(t, in) == Yield::NeedInput);
  CHECK(tok.state_for_tests() == TokState::AttributeName);
  s.append("ss=x>fin");
  CHECK(tok.next(t, in) == Yield::Token);
  CHECK_EQ(show_token(t), std::string("<div class=x>"));
  CHECK(tok.next(t, in) == Yield::Token);
  CHECK_EQ(show_token(t), std::string("'f'"));
}

TEST(web_html_tokenizer_stops_and_resumes_exactly_where_it_stopped) {
  // ⚠️ POURQUOI 300 CARACTÈRES : Interrupt::poll() ne consulte sa source qu'UN
  // PASSAGE SUR 256 (kPollInterval). Sur un document court, la source ne serait
  // JAMAIS consultée et le cas passerait au vert sans rien exercer -- le test
  // complaisant type. La source ne rend vrai QU'UNE FOIS : sans cela, la
  // reprise serait interrompue à son tour et le cas ne prouverait rien.
  std::string doc;
  for (int i = 0; i < 100; ++i) doc += "<b>x</b>";
  int vues = 0;
  Interrupt in([&] { return ++vues == 1; });

  InputStream s;
  s.append(doc);
  s.close();
  Tokenizer tok(s);

  std::vector<std::string> jetons;
  Token t;
  for (;;) {
    const Yield y = tok.next(t, in);
    if (y == Yield::Done) break;
    if (y == Yield::Interrupted) break;
    jetons.push_back(show_token(t));
    if (std::holds_alternative<EofToken>(t)) break;
  }
  CHECK(in.stopped());
  CHECK(!jetons.empty());
  const size_t avant = jetons.size();
  CHECK(avant < 301);   // il s'est arrêté AVANT la fin : sinon rien n'est prouvé

  // LA REPRISE : le moteur fait exactement cela (interrupt_->reset() avant
  // chaque passe de mise en page, renderer.cpp:435).
  in.reset();
  for (;;) {
    const Yield y = tok.next(t, in);
    if (y == Yield::Done) break;
    if (y == Yield::Interrupted) { jetons.push_back("!INTERRUPTED"); break; }
    jetons.push_back(show_token(t));
    if (std::holds_alternative<EofToken>(t)) break;
  }
  CHECK(jetons.size() > avant);

  // ET LE FLUX COMPLET EST IDENTIQUE À CELUI D'UNE PASSE SANS INTERRUPTION :
  // la reprise n'a ni perdu, ni dupliqué, ni décalé un seul jeton.
  const Flux droit = tokenize_all(doc);
  CHECK_EQ(joined(jetons), joined(droit.jetons));
}

namespace {

// La MÊME sérialisation canonique que tests/test_web_dom.cpp -- recopiée
// plutôt que partagée : un en-tête de test commun ferait qu'un défaut dans
// l'oracle ferait tomber deux fichiers de la même façon, et masquerait lequel
// des deux modules a bougé.
//
// ⚠️ CE NOM EST PRIS, ET LA TÂCHE 6 NE DOIT PAS LE REPRENDRE. Elle ajoute dans
// CE MÊME FICHIER une seconde sérialisation, au format tree-construction de
// html5lib (« | <html> », deux espaces par niveau, attributs triés) : elle
// s'appellera `serialize_h5(doc)`. Deux fonctions homonymes d'arités
// différentes formeraient une SURCHARGE, qui compile et qui rend illisible
// laquelle des deux un cas appelle.
std::string serialize_tree(const sshos::web::dom::Document& d, sshos::web::dom::NodeId n) {
  using namespace sshos::web::dom;
  if (!d.alive(n)) return "<mort>";
  std::string out;
  switch (*d.kind(n)) {
    case NodeKind::Document: out += "#document"; break;
    case NodeKind::DocumentType: out += "<!DOCTYPE " + std::string(*d.local_name(n)) + ">"; break;
    case NodeKind::Element: out += "<" + std::string(*d.local_name(n)) + ">"; break;
    case NodeKind::Text: out += "\"" + std::string(*d.data(n)) + "\""; break;
    case NodeKind::Comment: out += "<!--" + std::string(*d.data(n)) + "-->"; break;
  }
  // ⚠️ MÊME CORRECTION QUE DANS tests/test_web_dom.cpp : les trois feuilles ne
  // portent pas de parenthèses, sans quoi un nœud Text se lirait `"a"()` là où
  // toutes les chaînes attendues écrivent `"a"`.
  if (*d.kind(n) != NodeKind::Document && *d.kind(n) != NodeKind::Element) return out;
  out += "(";
  for (std::optional<NodeId> c = d.first_child(n); c; c = d.next_sibling(*c)) {
    out += serialize_tree(d, *c);
  }
  return out + ")";
}

// Fait passer un document entier par tokeniseur + constructeur d'arbre.
//
// ⚠️ LE PILOTE N'EST PLUS NU : `Action` porte trois valeurs depuis cette
// tâche, et un pilote qui n'honorerait que `Stop` tokeniserait
// `<title>a<b>c</title>` AUTREMENT que `HtmlParser` -- deux autorités sur le
// même état, et les six cas de cette section mentiraient sur ce que le
// moteur fait vraiment.
void build_tree(const std::string& doc, sshos::web::dom::Document& d,
                sshos::web::dom::Mutation& m) {
  InputStream s;
  s.append(doc);
  s.close();
  Tokenizer tok(s);
  TreeBuilder tb(m, d.root());
  Interrupt in;
  bool arrete = false;
  for (;;) {
    Token t;
    const Yield y = tok.next(t, in);
    if (y != Yield::Token) break;
    // ⚠️ `tb.accept(t)` NE DOIT PLUS ÊTRE APPELÉ UNE FOIS `arrete` À VRAI --
    // exactement le court-circuit `!arrete && tb.accept(t) == …` du pilote
    // d'origine (tâche 2), et la même garde que `HtmlParser::pump()`
    // (`if (!tb_stopped_) { … }`) en production. Un appel inconditionnel
    // laisse passer `<p>b</p>` après `</html>` sous #document, directement :
    // web_html_tree_builder_stops_after_the_closing_html_tag le mesure.
    if (!arrete) {
      const TreeBuilder::Action a = tb.accept(t);
      if (a == TreeBuilder::Action::SwitchTokenizer) {
        tok.set_content_mode(tb.requested_mode(), tb.requested_end_tag());
      } else if (a == TreeBuilder::Action::Stop) {
        arrete = true;
      }
    }
    if (std::holds_alternative<EofToken>(t)) break;
  }
}

// LA SÉRIALISATION CANONIQUE, au format tree-construction de html5lib : « | »,
// deux espaces par niveau, les attributs TRIÉS PAR NOM.
//
// ⚠️ ELLE S'APPELLE `serialize_h5`, ET SURTOUT PAS `serialize_tree` : ce
// fichier en porte DÉJÀ une, posée par la tâche 2, au format à parenthèses
// (`#document(<html>(<head>()<body>(<p>("a"))))`), et huit cas s'y appuient.
// Deux fonctions homonymes d'arités différentes formeraient une SURCHARGE, qui
// compile et qui rend illisible laquelle des deux un cas appelle.
//
// ⚠️ LE TRI N'EST PAS UN AVEU. L'ordre de document des attributs reste dans le
// DOM (§8.2, `attrs` est un vector), il n'est simplement pas ce que CE format
// compare : le format amont trie, et un comparateur qui ne trierait pas
// rejetterait des milliers de cas amont pour rien. L'ordre de document est
// couvert ailleurs, par web_dom_attributes_keep_their_document_order.
//
// ⚠️ L'ORDRE DE DÉFINITION EST CHARGE-PORTANT : `parse_to_tree()` appelle
// `serialize_h5()`, qui appelle `serialize_node_h5()`. En C++, à portée
// d'espace de noms, un nom doit être déclaré avant d'être utilisé -- d'où la
// déclaration anticipée, puis les deux corps, puis le pilote.
void serialize_node_h5(const dom::Document& doc, dom::NodeId n, int depth, std::string& out);

std::string serialize_h5(const dom::Document& doc) {
  std::string out;
  // ⚠️ PROFONDEUR 0, PAS 1, POUR LES ENFANTS DE LA RACINE : c'est ce qui fait
  // que <html>, un <!DOCTYPE> ou un commentaire de tête n'ont NULLE indentation
  // au-delà du « | » -- « | <html>\n », un seul espace -- et que ses propres
  // enfants (<head>, <body>) tombent à deux espaces. Une correction locale au
  // corps donné par la tâche : celui-ci appelait `serialize_node_h5(doc, *c, 1,
  // out)`, ce qui décale TOUT l'arbre d'un niveau et fait échouer chacun des
  // huit cas (22 assertions) qui comparent contre le format html5lib --
  // vérifié en retirant cette correction et en observant l'échec uniforme
  // (« obtenu » porte partout deux espaces de plus que « attendu »).
  for (std::optional<dom::NodeId> c = doc.first_child(doc.root()); c;
       c = doc.next_sibling(*c)) {
    serialize_node_h5(doc, *c, 0, out);
  }
  return out;
}

void serialize_node_h5(const dom::Document& doc, dom::NodeId n, int depth, std::string& out) {
  const std::optional<dom::NodeKind> k = doc.kind(n);
  if (!k) return;
  const std::string pad(static_cast<size_t>(depth) * 2, ' ');
  switch (*k) {
    case dom::NodeKind::Element: {
      out += "| " + pad + "<" + std::string(*doc.local_name(n)) + ">\n";
      std::vector<std::string_view> names = doc.attr_names_for_tests(n);
      std::sort(names.begin(), names.end());
      for (std::string_view a : names) {
        out += "| " + pad + "  " + std::string(a) + "=\"" +
               std::string(*doc.attr(n, a)) + "\"\n";
      }
      break;
    }
    case dom::NodeKind::Text:
      out += "| " + pad + "\"" + std::string(*doc.data(n)) + "\"\n";
      break;
    case dom::NodeKind::Comment:
      out += "| " + pad + "<!-- " + std::string(*doc.data(n)) + " -->\n";
      break;
    case dom::NodeKind::DocumentType:
      out += "| " + pad + "<!DOCTYPE " + std::string(*doc.local_name(n)) + ">\n";
      break;
    case dom::NodeKind::Document:
      break;
  }
  for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
    serialize_node_h5(doc, *c, depth + 1, out);
  }
}

// Analyse `src` EN ENTIER et rend l'arbre sérialisé au format html5lib.
// ⚠️ `Document` n'est ni copiable ni déplaçable (document.hpp) : ce helper ne
// peut pas en RENDRE un, il rend la sérialisation.
//
// ⚠️ QUATRE ISSUES DEPUIS LA TÂCHE 9 : le document est alimenté EN ENTIER puis
// CLOS, donc `NeedInput` ne peut plus revenir et l'Interrupt est libre, mais
// `AwaitingScript` PEUT revenir -- résolu par `resume_after_script()`, sans
// exécuter le script (décision 5) : sans cette branche, un document à
// `<script>` fait tourner cette boucle pour toujours.
std::string parse_to_tree(std::string_view src) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  p.append(src);
  p.close();
  Interrupt none;
  for (;;) {
    const html::ParseStatus s = p.pump(none);
    if (s == html::ParseStatus::AwaitingScript) { p.resume_after_script(); continue; }
    CHECK(s == html::ParseStatus::Done);
    break;
  }
  return serialize_h5(doc);
}

}  // namespace

TEST(web_html_tree_builder_synthesizes_html_head_and_body) {
  // RÈGLE 1 DE LA RÉCUPÉRATION (§7.4) : <html>, <head>, <body> sont
  // SYNTHÉTISÉS s'ils manquent, dans cet ordre, dès le premier jeton qui
  // l'exige. C'est ce qui donne à Document::body() une valeur TOUJOURS définie,
  // et donc au mode lecture un point de départ. Sans elle, une page sans
  // <body> peint un ÉCRAN BLANC.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<p>a</p>", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"a\"))))"));
  CHECK(d.body().valid());
  CHECK(d.head().valid());
}

TEST(web_html_tree_builder_does_not_duplicate_an_explicit_html_head_body) {
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<html><head><title>Titre</title></head><body><p>a</p><p>b</p></body></html>",
             d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>(<title>(\"Titre\"))"
                       "<body>(<p>(\"a\")<p>(\"b\"))))"));
  // ET LE PREMIER LECTEUR RÉEL DE Document::title() : le <title> passe par
  // RCDATA à la tâche 5, mais il est DÉJÀ dans l'arbre, au bon endroit.
  CHECK_EQ(std::string(d.title()), std::string("Titre"));
}

TEST(web_html_tree_builder_glues_characters_into_one_text_node) {
  // LE CAS CHAUD : les caractères arrivent UN PAR JETON. Un nœud Text par
  // point de code produirait quatre-vingt-dix mille nœuds pour un paragraphe
  // ordinaire, et l'étendue source de chacun serait juste -- ce qui rendrait
  // le défaut invisible à toute assertion de texte.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<p>abc</p>", d, m);
  const sshos::web::dom::NodeId p = *d.first_child(d.body());
  const sshos::web::dom::NodeId t = *d.first_child(p);
  CHECK_EQ(std::string(*d.data(t)), std::string("abc"));
  CHECK(!d.next_sibling(t).has_value());
  // L'ÉTENDUE COUVRE LES TROIS : c'est elle que le mode lecture recopiera dans
  // col_source, et text_in_range() rendrait « a » au lieu de « abc » sans elle.
  CHECK(*d.span(t) == (sshos::web::dom::SourceSpan{3, 6}));
}

TEST(web_html_tree_builder_an_explicit_body_tag_unwinds_the_open_elements) {
  // ⚠️ CONSTAT I3 DE LA REVUE : la branche html/head/body est bien discriminée
  // dans son ENSEMBLE, mais sa moitié « repli de pile »
  // (`open_.assign({html_})`) ne l'était par AUCUN cas -- toutes les fixtures
  // rencontraient `<body>` alors que la pile ne portait rien au-dessus de lui.
  //
  // Ici `<i>` et `<u>` sont ouverts quand `<body>` arrive. Avec le repli, la
  // pile redevient {html, body} et le `</u>` qui suit ne trouve plus rien à
  // dépiler : il est jeté, et « c » reste dans le corps. Sans le repli, la pile
  // garde {html, body, i, u, body}, `</u>` dépile jusqu'à `<i>`, et « c »
  // atterrit DANS le `<i>` -- à trois niveaux de son vrai parent.
  //
  // ⚠️ « "bc" », UN SEUL NŒUD, ET C'EST UNE CORRECTION FAITE PAR LA TÂCHE 6,
  // PAS UNE RÉGRESSION : ce cas date de la tâche 2 et attendait alors deux
  // nœuds Text adjacents, "b" puis "c", parce que le corps de la tâche 2
  // remettait `text_run_` à zéro sur CHAQUE balise fermante, jetée ou non. La
  // tâche 6 corrige exactement cette approximation (voir close_open() /
  // on(EndTagToken) dans tree_builder.cpp) : une balise fermante SANS EFFET
  // sur l'arbre -- ici `</u>`, jetée sans bruit -- ne doit PAS couper le nœud
  // Text en cours, exactement comme le fait « insert a character » de la
  // norme (WHATWG §13.2.6.1), qui ne regarde que le DERNIER ENFANT du point
  // d'insertion, jamais les jetons traités entretemps. La structure que ce
  // cas protège -- « c » retombe dans <body>, PAS dans <i> -- est INCHANGÉE ;
  // seul le découpage en nœuds d'un texte strictement équivalent bouge, et
  // web/paint/reading_mode.cpp::gather() (§10.3) ne distingue de toute façon
  // pas un nœud Text fusionné de deux nœuds adjacents -- aucun effet visible.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<i><u>a<body>b</u>c", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<i>(<u>(\"a\"))\"bc\")))"));
}

TEST(web_html_tree_builder_drops_an_end_tag_with_no_open_element) {
  // RÈGLE 4, MOITIÉ HAUTE : balise fermante sans ouvrante correspondante,
  // JETÉE SANS BRUIT. Les cinq autres règles de récupération sont la TÂCHE 6 :
  // ce cas épingle celle-ci pour qu'un document mal formé ne PLANTE pas dès
  // maintenant, pas pour prétendre que la récupération est écrite.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("</div><p>a</span></p>", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"a\"))))"));
}

TEST(web_html_tree_builder_unwinds_everything_at_end_of_file) {
  // RÈGLE 6 : à EOF tout est dépilé, AUCUN nœud n'est jeté. Un <p> jamais
  // refermé est un cas ORDINAIRE, pas une erreur.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<p>a<b>gras", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"a\"<b>(\"gras\")))))"));
}

TEST(web_html_tree_builder_stops_after_the_closing_html_tag) {
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<p>a</p></html><p>b</p>", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"a\"))))"));
}

TEST(web_html_tree_builder_synthesizes_a_body_for_a_document_that_starts_with_text) {
  // ⚠️ CAS AJOUTÉ AU CORPS DE LA TÂCHE 2, ET IL FERME UN TROU MESURÉ : le
  // corps annonçait que retirer `ensure_skeleton()` de la branche
  // CharacterToken ferait tomber `..._synthesizes_html_head_and_body`. Il ne
  // le fait PAS -- cette fixture-là commence par `<p>`, donc c'est la branche
  // StartTagToken qui a déjà bâti le squelette. AUCUNE fixture de la tâche ne
  // commençait par du TEXTE. Sans la garde, « bonjour » s'insère directement
  // sous le #document et Document::body() reste une ABSENCE : écran blanc.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("bonjour<p>a</p>", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(\"bonjour\"<p>(\"a\"))))"));
  CHECK(d.body().valid());
}

TEST(web_html_tree_builder_opens_a_new_text_node_after_a_closing_tag) {
  // ⚠️ CAS AJOUTÉ AU CORPS DE LA TÂCHE 2, MÊME RAISON : `text_ = kNullNode`
  // de la branche EndTagToken n'était discriminée par AUCUNE fixture -- aucune
  // n'avait de texte JUSTE APRÈS une balise fermante. Sans elle, « suite » se
  // colle au nœud Text de <b>, qui vient pourtant d'être dépilé : le texte
  // atterrit dans le mauvais élément, et l'étendue source suit.
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<p>a<b>gras</b>suite</p>", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"a\"<b>(\"gras\")\"suite\"))))"));
}

// ----------------------------------------------------------------------------
// LE PLAFOND DE PROFONDEUR -- LE QUADRATIQUE QUI AVAIT ÉTÉ DÉPLACÉ, PAS RETIRÉ.
// ----------------------------------------------------------------------------

// ⚠️ CE CAS EXISTE PARCE QUE SON PRÉDÉCESSEUR AVAIT ÉTÉ RÉÉCRIT POUR ÉVITER LE
// CHEMIN LENT. `web_paint_..._does_not_blow_the_stack` bâtissait son arbre
// DE BAS EN HAUT ET DÉTACHÉ -- donc en O(n) -- pour ne pas payer le coût qu'il
// nommait ; et `web_dom_building_a_deep_tree_...` avait vu sa profondeur
// ramenée de 80 000 à 2 000. Aucun des deux ne pouvait plus voir que la
// tâche 7 avait remis un O(n²) dans `Mutation::touch()`. La revue finale l'a
// mesuré à **94 512 ms pour 240 Ko** de `<b>` imbriqués -- PIRE que les
// 51 200 ms d'origine.
//
// ⚠️ IL ASSERTE DES PAS, JAMAIS DES MILLISECONDES. Un `CHECK` de délai sur ce
// chemin serait faux deux fois : trop lâche en Release, rouge sous ASan, et de
// toute façon un test qui MESURE LE SYMPTÔME. `propagation_steps_for_tests()`
// compte le DÉGÂT lui-même -- le nombre de pas de remontée d'ancêtres.
//
// SANS `TreeBuilder::kMaxProfondeur` : 4 000 niveaux coûtent 4 000²/2 = 8 000
// 000 pas. AVEC : ~250 pas par balise, soit ~1 000 000. Le seuil est posé au
// double du réel et au quart du cassé.
TEST(web_html_tree_a_deep_document_does_not_pay_the_square_of_its_size) {
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  std::string src;
  for (int i = 0; i < 4000; ++i) src += "<b>";
  src += "fond";
  build_tree(src, d, m);

  const size_t pas = d.propagation_steps_for_tests();
  CHECK(pas < size_t(2000000));
  // ET LE TÉMOIN QUI REND LE SEUIL LISIBLE : il est bien FRANCHI par le
  // comportement d'avant (4000*4000/2 = 8 000 000).
  CHECK(size_t(4000) * 4000 / 2 > size_t(2000000));
}

// LA MOITIÉ QUI COMPTE AUTANT : APLATIR N'EST PAS PERDRE.
// Blink fait exactement cela (`kMaximumHTMLParserDOMTreeDepth`) -- l'élément
// excédentaire est CRÉÉ et RATTACHÉ à l'ancêtre du plafond. Le texte du fond
// du document reste donc dans l'arbre, et le nombre de nœuds est INTACT.
TEST(web_html_tree_a_very_deep_document_stays_under_the_depth_ceiling) {
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  std::string src;
  for (int i = 0; i < 3000; ++i) src += "<b>";
  src += "fond";
  build_tree(src, d, m);

  // (1) LA PROFONDEUR EST BORNÉE -- descente itérative, jamais récursive.
  size_t prof = 0;
  for (std::optional<sshos::web::dom::NodeId> c = d.first_child(d.root()); c;) {
    ++prof;
    const std::optional<sshos::web::dom::NodeId> f = d.first_child(*c);
    if (!f) break;
    c = f;
  }
  CHECK(prof < size_t(300));

  // (2) AUCUN NŒUD N'EST PERDU : 3 000 <b> + html + head + body + le texte.
  CHECK_EQ(d.node_count_for_tests(), size_t(3005));

  // (3) LE TEXTE DU FOND EST TOUJOURS DANS L'ARBRE, sous un <b>.
  bool trouve = false;
  for (uint32_t i = 0; i < 4000 && !trouve; ++i) {
    // balayage par la seule surface publique : on redescend l'arbre aplati
    // depuis <body> et on cherche le nœud Texte.
    (void)i;
    std::vector<sshos::web::dom::NodeId> pile{d.body()};
    while (!pile.empty()) {
      const sshos::web::dom::NodeId n = pile.back();
      pile.pop_back();
      if (d.kind(n) == sshos::web::dom::NodeKind::Text && d.data(n) == "fond") {
        trouve = true;
        const std::optional<sshos::web::dom::NodeId> p = d.parent(n);
        CHECK(p.has_value() && d.local_name(*p) == "b");
        break;
      }
      for (std::optional<sshos::web::dom::NodeId> c = d.first_child(n); c;
           c = d.next_sibling(*c)) {
        pile.push_back(*c);
      }
    }
    break;
  }
  CHECK(trouve);
}

TEST(web_html_parser_builds_a_tree_from_slices_and_says_when_it_needs_more) {
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  HtmlParser parser(m, d.root());
  Interrupt in;

  const std::string doc = "<p>un</p><p>deux</p>";
  size_t fed = 0;
  int tours = 0;
  for (;;) {
    const ParseStatus st = parser.pump(in);
    if (st == ParseStatus::Done) break;
    if (st == ParseStatus::Interrupted) { CHECK(false); break; }
    // NeedInput : LA TRANCHE SUIVANTE, quatre octets à la fois -- c'est ce
    // découpage-là qui rend la reprise au milieu d'un jeton exercée en
    // PRODUCTION, sur chaque page.
    if (fed >= doc.size()) {
      parser.close();
    } else {
      const size_t n = std::min<size_t>(4, doc.size() - fed);
      parser.append(std::string_view(doc).substr(fed, n));
      fed += n;
    }
    if (++tours > 100) { CHECK(false); break; }   // jamais de boucle infinie
  }
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"un\")<p>(\"deux\"))))"));

  // APRÈS Done, pump() RESTE À Done : rien ne se rejoue, rien ne se duplique.
  CHECK(parser.pump(in) == ParseStatus::Done);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<p>(\"un\")<p>(\"deux\"))))"));
}

TEST(web_html_parser_hands_back_the_control_when_interrupted_and_resumes) {
  // ⚠️ `Interrupted` EST UN ABANDON DE COURTOISIE, pas une suspension
  // sémantique : l'analyseur POURRAIT continuer, on lui demande de rendre la
  // main. Le moteur A LE DROIT DE BLOQUER (§3.3 du maître) : ce n'est JAMAIS
  // un budget de trame qui le produit, seulement Interrupt::stopped().
  std::string doc;
  for (int i = 0; i < 100; ++i) doc += "<p>x</p>";
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  HtmlParser parser(m, d.root());
  parser.append(doc);
  parser.close();

  int vues = 0;
  Interrupt in([&] { return ++vues == 1; });
  CHECK(parser.pump(in) == ParseStatus::Interrupted);
  CHECK(in.stopped());
  const std::string partiel = serialize_tree(d, d.root());
  CHECK(partiel.find("<p>") != std::string::npos);   // il a commencé
  CHECK(partiel.size() < 100 * 14);                  // et il n'a PAS fini

  in.reset();
  CHECK(parser.pump(in) == ParseStatus::Done);
  const std::string complet = serialize_tree(d, d.root());
  CHECK(complet.size() > partiel.size());

  // LE MÊME DOCUMENT, D'UNE SEULE TRAITE : la reprise n'a ni perdu, ni
  // dupliqué, ni décalé un seul nœud.
  sshos::web::dom::Document d2;
  sshos::web::dom::Mutation m2(d2);
  HtmlParser p2(m2, d2.root());
  p2.append(doc);
  p2.close();
  Interrupt libre;
  CHECK(p2.pump(libre) == ParseStatus::Done);
  CHECK_EQ(complet, serialize_tree(d2, d2.root()));
}

TEST(web_html_tree_builder_reports_only_a_late_meta_charset) {
  sshos::web::dom::Document doc;
  sshos::web::dom::Mutation mut(doc);
  HtmlParser p(mut, doc.root());
  Interrupt in;
  // Un <meta> DANS le pré-balayage : rien à signaler, decide() l'a déjà lu.
  p.append("<meta charset=windows-1252><p>a</p>");
  p.close();
  CHECK(p.pump(in) == ParseStatus::Done);
  CHECK(!p.tree_builder().discovered_encoding().has_value());
}

TEST(web_html_tree_builder_reports_a_meta_charset_beyond_the_prescan) {
  sshos::web::dom::Document doc;
  sshos::web::dom::Mutation mut(doc);
  HtmlParser p(mut, doc.root());
  Interrupt in;
  std::string bourrage = "<p>";
  bourrage.append(text::kSniffBytes, 'x');
  bourrage += "</p><meta charset=windows-1252><p>a</p>";
  p.append(bourrage);
  p.close();
  CHECK(p.pump(in) == ParseStatus::Done);
  const auto e = p.tree_builder().discovered_encoding();
  REQUIRE(e.has_value());
  CHECK(*e == text::Encoding::Windows1252);
}

// ----------------------------------------------------------------------------
// LES SIX RÈGLES DE RÉCUPÉRATION (§7.4, tâche 6), UNE PAR CAS, PLUS LA
// DÉCOUVERTE D'ENCODAGE ET LA REVALIDATION DE LA PILE.
// ----------------------------------------------------------------------------

// RÈGLE 1 -- les trois synthèses. C'est elle qui donne à Document::body() une
// valeur TOUJOURS définie, donc au mode lecture un point de départ.
TEST(web_html_tree_synthesises_html_head_and_body) {
  CHECK_EQ(parse_to_tree("hello"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"
                       "|     \"hello\"\n"));

  // Un élément de <head> N'OUVRE PAS <body> ; le texte qui suit, si.
  CHECK_EQ(parse_to_tree("<title>t</title>hello"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|     <title>\n"
                       "|       \"t\"\n"
                       "|   <body>\n"
                       "|     \"hello\"\n"));

  // Les BLANCS avant <body> ne l'ouvrent pas, et ils sont jetés.
  CHECK_EQ(parse_to_tree("  \n<p>x"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"
                       "|     <p>\n"
                       "|       \"x\"\n"));

  // ET LE DOCUMENT VIDE : la règle 6 synthétise quand même les trois, sinon
  // Document::body() serait nul et ReadingModeBuilder::rebuild() n'aurait
  // aucun point de départ.
  CHECK_EQ(parse_to_tree(""),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"));
}

// RÈGLE 2 -- les quatorze éléments vides n'ouvrent JAMAIS, et le `/` est ignoré.
TEST(web_html_tree_a_void_element_never_opens) {
  CHECK_EQ(parse_to_tree("<p>a<br>b"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"
                       "|     <p>\n"
                       "|       \"a\"\n"
                       "|       <br>\n"
                       "|       \"b\"\n"));

  // Le `/` final d'un <hr/> est ignoré -- et <hr> ne se referme pas non plus
  // sur la balise fermante d'un autre élément.
  CHECK_EQ(parse_to_tree("<hr/>"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"
                       "|     <hr>\n"));

  // ET LE `/` SUR UN ÉLÉMENT NON VIDE EST IGNORÉ AUSSI : <div/> ouvre.
  CHECK_EQ(parse_to_tree("<div/>a</div>b"),
           std::string("| <html>\n"
                       "|   <head>\n"
                       "|   <body>\n"
                       "|     <div>\n"
                       "|       \"a\"\n"
                       "|     \"b\"\n"));
}

// RÈGLE 3 -- les TROIS auto-fermetures, et la borne de portée qui sauve les
// listes imbriquées.
TEST(web_html_tree_the_three_auto_closures) {
  CHECK_EQ(parse_to_tree("<p>One<p>Two"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <p>\n|       \"One\"\n"
                       "|     <p>\n|       \"Two\"\n"));

  CHECK_EQ(parse_to_tree("<ul><li>a<li>b</ul>"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <ul>\n"
                       "|       <li>\n|         \"a\"\n"
                       "|       <li>\n|         \"b\"\n"));

  CHECK_EQ(parse_to_tree("<h1>a<h2>b"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <h1>\n|       \"a\"\n"
                       "|     <h2>\n|       \"b\"\n"));

  // ⚠️ LA BORNE DE PORTÉE, ET C'EST ELLE QUI DÉCIDE DU MODE LECTURE : un <li>
  // ouvert dans une liste IMBRIQUÉE ne doit PAS fermer le <li> du dessus,
  // sinon la liste extérieure se referme au premier élément de l'intérieure et
  // toute la suite du document remonte d'un niveau.
  CHECK_EQ(parse_to_tree("<ul><li>a<ul><li>b"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <ul>\n"
                       "|       <li>\n|         \"a\"\n"
                       "|         <ul>\n"
                       "|           <li>\n|             \"b\"\n"));

  // </p> SANS <p> OUVERT CRÉE UN <p> VIDE -- c'est la norme, et c'est ce que
  // font tous les navigateurs.
  CHECK_EQ(parse_to_tree("</p>"),
           std::string("| <html>\n|   <head>\n|   <body>\n|     <p>\n"));

  // ⚠️ LA BORNE DE PORTÉE VAUT AUSSI POUR close_open_heading(), SYMÉTRIQUE DE
  // CELLE DE close_open() CI-DESSUS -- et sans elle AUCUN cas de ce fichier
  // ne rougissait avant le tour de correction 1. `<div>` est une borne de
  // portée (is_scope_boundary) ; sans le retour anticipé sur elle, le second
  // <h1> chercherait le PREMIER à travers le <div>, le trouverait, et
  // fermerait LES DEUX -- le second <h1> deviendrait alors un FRÈRE du
  // premier au lieu d'un enfant du <div>. Discriminée par mutation (rapport
  // de tâche, tour de correction 1) : retirer la garde rougit CETTE
  // assertion, précisément.
  CHECK_EQ(parse_to_tree("<h1>a<div><h1>b"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <h1>\n|       \"a\"\n"
                       "|       <div>\n"
                       "|         <h1>\n|           \"b\"\n"));
}

// RÈGLE 4 -- la fermante sans ouvrante est jetée SANS BRUIT ; la fermante qui
// correspond plus bas dépile jusqu'à elle INCLUS.
TEST(web_html_tree_end_tags_are_dropped_or_pop_through) {
  CHECK_EQ(parse_to_tree("<p>a</div>b"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <p>\n|       \"ab\"\n"));

  CHECK_EQ(parse_to_tree("</b>x"),
           std::string("| <html>\n|   <head>\n|   <body>\n|     \"x\"\n"));

  // </div> ferme AUSSI le <span> resté ouvert au-dessus de lui.
  CHECK_EQ(parse_to_tree("<div><span>x</div>y"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <div>\n|       <span>\n|         \"x\"\n"
                       "|     \"y\"\n"));
}

// RÈGLE 5 -- l'élément inconnu est un conteneur générique, ses enfants
// s'imbriquent normalement.
TEST(web_html_tree_an_unknown_element_is_a_generic_container) {
  CHECK_EQ(parse_to_tree("<foo>a<bar>b</bar></foo>c"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <foo>\n|       \"a\"\n"
                       "|       <bar>\n|         \"b\"\n"
                       "|     \"c\"\n"));
}

// RÈGLE 6 -- EOF dépile tout et NE JETTE AUCUN NŒUD.
TEST(web_html_tree_eof_unwinds_without_dropping_a_node) {
  CHECK_EQ(parse_to_tree("<div><p>a"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <div>\n|       <p>\n|         \"a\"\n"));
}

// LE DOCTYPE, LES COMMENTAIRES, ET LES ATTRIBUTS DÉDUPLIQUÉS.
//
// ⚠️ « <!--  c  -->», DEUX ESPACES DE CHAQUE CÔTÉ, ET C'EST VOULU. Le
// tokeniseur stocke la donnée d'un commentaire VERBATIM (tokenizer.cpp, état
// Comment : aucun rognage) ; pour la source `<!-- c -->`, la donnée est donc
// " c " avec ses deux espaces d'origine. `serialize_node_h5()` enveloppe
// ensuite INCONDITIONNELLEMENT avec « <!-- » et « -->», comme le fait le vrai
// format html5lib amont -- il n'existe AUCUN rognage nulle part dans la
// chaîne. Le premier jet de ce cas écrivait « <!-- c --> » à un seul espace :
// FAUX, vérifié en traçant les deux corps (tokeniseur et sérialiseur) donnés
// tels quels -- aucun des deux n'ôte jamais un caractère de bord.
TEST(web_html_tree_doctype_comment_and_attributes) {
  CHECK_EQ(parse_to_tree("<!DOCTYPE html><!-- c --><p id=\"a\" class=\"b\">x"),
           std::string("| <!DOCTYPE html>\n"
                       "| <!--  c  -->\n"
                       "| <html>\n|   <head>\n|   <body>\n"
                       "|     <p>\n"
                       "|       class=\"b\"\n"
                       "|       id=\"a\"\n"
                       "|       \"x\"\n"));

  // LE PREMIER DOUBLON GAGNE -- règle WHATWG, appliquée par le tokeniseur.
  CHECK_EQ(parse_to_tree("<p id=\"a\" id=\"b\">x"),
           std::string("| <html>\n|   <head>\n|   <body>\n"
                       "|     <p>\n|       id=\"a\"\n|       \"x\"\n"));
}

// LES CINQ MODES DE CONTENU, POSÉS PAR LE CONSTRUCTEUR D'ARBRE.
TEST(web_html_tree_switches_the_tokenizer_content_mode) {
  // RCDATA : le <b> intérieur est du TEXTE, pas un élément.
  CHECK_EQ(parse_to_tree("<title>a<b>c</title>"),
           std::string("| <html>\n|   <head>\n"
                       "|     <title>\n|       \"a<b>c\"\n"
                       "|   <body>\n"));

  // RAWTEXT : <style> reste dans <head>, et « z » ouvre <body>.
  CHECK_EQ(parse_to_tree("<style>x<y</style>z"),
           std::string("| <html>\n|   <head>\n"
                       "|     <style>\n|       \"x<y\"\n"
                       "|   <body>\n|     \"z\"\n"));
}

// discovered_encoding() -- LES DEUX FORMES, LE PREMIER GAGNANT, ET L'ÉTIQUETTE
// INCONNUE QUI NE CONSOMME PAS LE TOUR.
//
// ⚠️ TOUS LES <meta> DE CE CAS SONT POUSSÉS AU-DELÀ DE `kSniffBytes`, ET CE
// N'EST PAS UNE PRÉCAUTION : `discovered_encoding()` ne signale QUE le <meta>
// tardif (§6, et le contrat écrit dans tree_builder.hpp). Dans les 1024
// premiers octets, `text::decide()` l'a DÉJÀ lu et le décodeur est déjà le bon
// -- le signaler ferait redémarrer le moteur pour arriver au même encodage, une
// reconstruction complète de l'arbre pour rien, sur CHAQUE page ordinaire, qui
// porte justement son <meta> en tête. Une première rédaction de ce cas passait
// des fixtures nues (`found("<meta charset=\"windows-1252\">")`) : elles
// rendaient toutes `std::nullopt`, en contradiction directe avec
// `web_html_tree_builder_reports_only_a_late_meta_charset` (tâche 3).
TEST(web_html_tree_discovers_a_meta_charset) {
  // Du bourrage qui pousse ce qui suit derrière le pré-balayage.
  auto tardif = [](std::string_view suite) {
    std::string s = "<p>";
    s.append(text::kSniffBytes, 'x');
    s += "</p>";
    s.append(suite);
    return s;
  };
  auto found = [&](std::string_view suite) -> std::optional<text::Encoding> {
    dom::Document doc;
    dom::Mutation mut(doc);
    html::HtmlParser p(mut, doc.root());
    p.append(tardif(suite));
    p.close();
    Interrupt none;
    // Alimenté en entier puis clos, Interrupt libre : les seules issues sont
    // Done et, depuis la tâche 9, AwaitingScript -- aucune fixture de ce cas
    // ne porte de <script>, mais la boucle le supporte comme les autres.
    for (;;) {
      const html::ParseStatus s = p.pump(none);
      if (s == html::ParseStatus::AwaitingScript) { p.resume_after_script(); continue; }
      CHECK(s == html::ParseStatus::Done);
      break;
    }
    return p.tree_builder().discovered_encoding();
  };

  CHECK(found("<meta charset=\"windows-1252\">") == text::Encoding::Windows1252);

  // La forme http-equiv, avec son paramètre noyé dans le type de média.
  CHECK(found("<meta http-equiv=\"Content-Type\" "
              "content=\"text/html; charset=iso-8859-1\">") == text::Encoding::Windows1252);

  // LE PREMIER GAGNE : le second <meta> ne l'écrase pas.
  CHECK(found("<meta charset=\"utf-8\"><meta charset=\"windows-1252\">") ==
        text::Encoding::Utf8);

  // ⚠️ MAIS UNE ÉTIQUETTE INCONNUE NE CONSOMME PAS LE TOUR : sinon un
  // <meta charset="unicode"> en tête d'une page latin-1 masquerait le vrai
  // <meta> qui suit, et la page sortirait en mojibake sur chaque accent.
  CHECK(found("<meta charset=\"chinois\"><meta charset=\"windows-1252\">") ==
        text::Encoding::Windows1252);

  CHECK(found("<p>rien</p>") == std::nullopt);
  // ET LE <meta> DU PRÉ-BALAYAGE NE SIGNALE RIEN, c'est l'autre moitié du
  // contrat -- celle que la tâche 3 a déjà épinglée.
  CHECK(found("") == std::nullopt);
}

// LA POIGNÉE MORTE DÉPILÉE -- revalidate_open_elements(), et son SEUL cas.
// ⚠️ ORPHELINE DÉCLARÉE N° 8 DU §15.1, ET ELLE NAÎT ICI. Son appelant de
// production est `HtmlParser::resume_after_script()`, TÂCHE 9 ; sa branche
// discriminante -- dépiler un nœud MORT -- n'a AUCUN producteur au J2, parce
// que seul un script peut retirer un élément que la pile tient encore. Ce cas
// la produit À LA MAIN, par la porte, ce qui est le seul moyen d'exercer la
// branche avant le J3. CE PARAGRAPHE DOIT ÊTRE RETIRÉ quand web/js arrive.
// ⚠️ ET LA TÂCHE 12 A FERMÉ L'AUTRE MOITIÉ : ce cas-ci exerçait la MÉTHODE,
// pas son APPEL depuis `HtmlParser::resume_after_script()` -- retirer cet
// appel ne faisait échouer aucun cas (mutation M11bis de la campagne du
// jalon, SURVIVANTE). Le cas
// web_html_parser_resuming_drops_the_open_elements_that_died_meanwhile,
// plus bas dans ce fichier, tue désormais ce mutant.
TEST(web_html_tree_revalidate_pops_the_dead_handles_only) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::TreeBuilder tb(mut, doc.root());

  // <html><body><div><span> : quatre éléments ouverts.
  for (const char* nom : {"html", "body", "div", "span"}) {
    html::StartTagToken t;
    t.name = nom;
    CHECK(tb.accept(html::Token{t}) == html::TreeBuilder::Action::Continue);
  }
  const size_t avant = tb.open_elements_for_tests();
  CHECK(avant >= 4);

  // Rien de mort : la pile ne bouge PAS. Sans cette moitié, une méthode qui
  // viderait tout passerait la seconde -- le test complaisant type.
  tb.revalidate_open_elements();
  CHECK_EQ(tb.open_elements_for_tests(), avant);

  // On tue le SOMMET par la porte, comme un script le fera au J3.
  const dom::NodeId div = *doc.first_child(doc.body());
  const dom::NodeId span = *doc.first_child(div);
  CHECK(mut.destroy(span));
  tb.revalidate_open_elements();
  CHECK_EQ(tb.open_elements_for_tests(), avant - 1);

  // ET ELLE S'ARRÊTE AU PREMIER VIVANT : `div` est encore là.
  tb.revalidate_open_elements();
  CHECK_EQ(tb.open_elements_for_tests(), avant - 1);
  CHECK(doc.alive(div));
}

// force_quirks -- POSÉ PAR LE TOKENISEUR, PORTÉ PAR LA PORTE, LU SUR LE
// DOCUMENT. ⚠️ §15.1 n° 11 : « Document DOIT exposer leurs accesseurs, sinon
// c'est de la mémoire en écriture seule ». Sans le cinquième paramètre de
// create_doctype(), AUCUN verbe de Mutation ne pouvait l'écrire.
TEST(web_html_tree_carries_the_force_quirks_flag_to_the_document) {
  {
    dom::Document doc;
    dom::Mutation mut(doc);
    html::HtmlParser p(mut, doc.root());
    p.append("<!DOCTYPE html><p>x");
    p.close();
    Interrupt none;
    CHECK(p.pump(none) == html::ParseStatus::Done);
    REQUIRE(doc.doctype().has_value());
    CHECK(!doc.force_quirks());
  }
  {
    // Un DOCTYPE SANS NOM force le mode quirks (tâche 5, état BeforeDoctypeName).
    dom::Document doc;
    dom::Mutation mut(doc);
    html::HtmlParser p(mut, doc.root());
    p.append("<!DOCTYPE><p>x");
    p.close();
    Interrupt none;
    CHECK(p.pump(none) == html::ParseStatus::Done);
    REQUIRE(doc.doctype().has_value());
    CHECK(doc.force_quirks());
  }
  {
    // AUCUN DOCTYPE : false, et c'est une DÉVIATION DÉCLARÉE. Un navigateur
    // conforme met une page sans DOCTYPE en quirks ; ce moteur rend `false`
    // parce que rien ne le lit avant le J4 et qu'inventer un `true` que
    // personne ne vérifie serait un fait affiché sans producteur. Le J4, avec
    // la cascade, tranche pour de bon.
    dom::Document doc;
    dom::Mutation mut(doc);
    html::HtmlParser p(mut, doc.root());
    p.append("<p>x");
    p.close();
    Interrupt none;
    CHECK(p.pump(none) == html::ParseStatus::Done);
    CHECK(!doc.doctype().has_value());
    CHECK(!doc.force_quirks());
  }
}

// ----------------------------------------------------------------------------
// LES CAS UNITAIRES D'`InputStream` (tâche 4) : le point d'insertion en PILE,
// la compaction à TROIS rebasages, et le quota.
// ----------------------------------------------------------------------------

using sshos::web::dom::WriteOutcome;

namespace {
std::string vider(InputStream& in) {
  std::string s;
  for (int c = in.next(); c >= 0; c = in.next()) s += static_cast<char>(c);
  return s;
}
}  // namespace

TEST(web_html_input_stream_a_write_without_an_insertion_point_is_refused) {
  // LE RETOUR TERNAIRE, ET POURQUOI CE N'EST PAS UN bool : `NoInsertionPoint`
  // veut dire « hors analyse », donc document.open() implicite au J3. Un
  // booléen ne peut pas l'exprimer, et le type de RETOUR est justement ce
  // qu'on ne peut pas changer après coup sans toucher chaque liaison.
  InputStream in;
  in.append("abc");
  CHECK(!in.has_insertion_point());
  CHECK(in.write_at_insertion_point("x") == WriteOutcome::NoInsertionPoint);
  in.close();
  CHECK_EQ(vider(in), std::string("abc"));
}

TEST(web_html_input_stream_a_pop_without_a_push_is_a_no_op) {
  // ⚠️ CE CAS EXISTE PARCE QUE LA REVUE A FALSIFIÉ SA DÉCLARATION. Le rapport
  // du premier jet déclarait la garde `if (!insertion_points_.empty())` de
  // pop_insertion_point() « non discriminée, et il ne doit pas y en avoir » :
  // c'était FAUX. `pop_back()` sur un vector vide décrémente `_M_finish` sous
  // `_M_start`, donc `empty()` devient faux, `size()` devient énorme, et la
  // lecture suivante SEGFAUTE -- mesuré, en Release, en trois lignes.
  //
  // La garde est donc CONTRACTUELLE, pas défensive : `pop_insertion_point()`
  // est PUBLIQUE et son en-tête n'énonce aucune précondition, donc le code a
  // choisi de tolérer le pop orphelin en silence. Un contrat se teste.
  InputStream in;
  in.pop_insertion_point();                // pop sur une pile VIDE
  CHECK(!in.has_insertion_point());
  in.append("ab");
  in.push_insertion_point();
  in.pop_insertion_point();
  in.pop_insertion_point();                // un pop DE TROP, apres un push legitime
  CHECK(!in.has_insertion_point());
  CHECK(in.write_at_insertion_point("x") == WriteOutcome::NoInsertionPoint);
  in.close();
  CHECK_EQ(vider(in), std::string("ab"));
}

TEST(web_html_input_stream_an_empty_write_is_not_an_insertion) {
  // ⚠️ LA PREMIÈRE DES DEUX FORMES DÉGÉNÉRÉES D'O2, FERMÉE MÉCANIQUEMENT : un
  // axe d'insertion à CHAÎNE VIDE passerait tout l'oracle avec un
  // `write_at_insertion_point(std::string_view) {}` à corps vide. La parade
  // est la statistique `at < buf_.size()`, et elle ne vaut que si une écriture
  // vide ne la gonfle PAS -- sans quoi il suffirait d'écrire "" à chaque
  // position pour la faire monter sans jamais déplacer un octet.
  // C'est le cas qui discrimine `if (utf8.empty()) return;` dans insert_at().
  InputStream in;
  in.append("abc");
  in.push_insertion_point();
  CHECK(in.write_at_insertion_point("") == WriteOutcome::Written);
  CHECK_EQ(in.midbuffer_insertions_for_tests(), size_t{0});
  CHECK_EQ(in.written_for_tests(), size_t{0});
  CHECK(in.write_at_insertion_point("X") == WriteOutcome::Written);
  CHECK_EQ(in.midbuffer_insertions_for_tests(), size_t{1});
  in.pop_insertion_point();
  in.close();
  CHECK_EQ(vider(in), std::string("Xabc"));
}

TEST(web_html_input_stream_the_insertion_point_is_a_stack_not_a_slot) {
  // ⚠️ LE WHATWG EXIGE DE SAUVER ET RESTAURER LE POINT D'INSERTION AUTOUR DE
  // L'EXÉCUTION D'UN SCRIPT (« let the old insertion point have the same value
  // as the current insertion point »). Une std::optional unique perd le point
  // du script ENGLOBANT, et le write suivant atterrit au mauvais endroit -- en
  // silence.
  //
  // ⚠️ ET LES DEUX POINTS RESTENT DEVANT `pos_` : c'est l'invariant `ip >= pos_`
  // du théorème de stabilité. Le point INTÉRIEUR naît à l'intérieur du texte
  // que le point EXTÉRIEUR vient d'écrire -- exactement la forme d'un
  // document.write imbriqué -- et le point extérieur, lui, est DÉJÀ au-delà.
  InputStream in;
  in.append("Z");                          // la queue non consommee
  in.push_insertion_point();               // point EXTERIEUR, a l'indice 0
  CHECK(in.write_at_insertion_point("<s>") == WriteOutcome::Written);
  CHECK_EQ(in.next(), int('<'));           // le tokeniseur avance DANS l'ecrit
  CHECK_EQ(in.next(), int('s'));           // pos_ = 2, exterieur = 3
  in.push_insertion_point();               // point INTERIEUR, a l'indice 2
  CHECK(in.write_at_insertion_point("I") == WriteOutcome::Written);
  in.pop_insertion_point();
  CHECK(in.has_insertion_point());         // l'exterieur est TOUJOURS la
  CHECK(in.write_at_insertion_point("E") == WriteOutcome::Written);
  in.pop_insertion_point();
  CHECK(!in.has_insertion_point());
  in.close();
  // « I » est allé à l'indice 2, « E » à l'indice 4 (le point extérieur, qui a
  // avancé de l'écriture intérieure) : le point extérieur n'a pas été écrasé
  // par le point intérieur.
  CHECK_EQ(vider(in), std::string("I>EZ"));
}

TEST(web_html_input_stream_an_insertion_never_moves_a_consumed_byte) {
  // LE THÉORÈME DE STABILITÉ (§4.6). C'est lui, et lui seul, qui autorise un
  // tampon PLAT et permet à SourcePos{size_t} -- figé au J1, consommé par
  // text_in_range() et source_at() -- de survivre à document.write.
  InputStream in;
  in.append("abcdefgh");
  std::string consomme;
  for (int i = 0; i < 4; ++i) consomme += static_cast<char>(in.next());
  const size_t avant = in.pos();
  in.push_insertion_point();
  (void)in.write_at_insertion_point("ZZZ");
  in.pop_insertion_point();
  CHECK_EQ(in.pos(), avant);               // le curseur n'a pas bougé
  in.unconsume(4);
  in.close();
  const std::string tout = vider(in);
  CHECK_EQ(tout.substr(0, 4), consomme);   // les octets consommés sont INTACTS
  CHECK_EQ(tout, std::string("abcdZZZefgh"));
}

TEST(web_html_input_stream_a_write_beyond_the_quota_is_refused) {
  // kMaxWrittenBytes est PUBLIQUE pour qu'un cas construise une charge
  // EXACTEMENT à la limite, comme kMaxDataUrlBytes.
  // ⚠️ VALEUR PROVISOIRE, NON MESURÉE, ET DÉCLARÉE TELLE : elle borne un coût
  // en O(queue non consommée) PAR ÉCRITURE, et le J2 n'a AUCUN producteur
  // d'écriture. Mesure au J3, protocole de kMaxFileBytes. Ne pas la citer
  // comme un fait : le premier relevé de kMaxFileBytes avait gravé
  // « 230,0 ms » alors que c'était du bruit.
  InputStream in;
  in.append("x");
  in.push_insertion_point();
  const std::string gros(InputStream::kMaxWrittenBytes - 4, 'a');
  CHECK(in.write_at_insertion_point(gros) == WriteOutcome::Written);
  CHECK(in.write_at_insertion_point("abcd") == WriteOutcome::Written);
  CHECK_EQ(in.written_for_tests(), InputStream::kMaxWrittenBytes);
  CHECK(in.write_at_insertion_point("e") == WriteOutcome::Quota);
}

TEST(web_html_input_stream_compaction_rebases_the_cursor) {
  // REBASAGE (1) : `pos_`. C'EST LE DÉFAUT CONNU DE FrameReader::compact()
  // (common/framing.cpp:24 et :43), une couche plus bas.
  InputStream in;
  in.set_compact_at_for_tests(80);
  in.append(std::string(300, 'a') + "FIN");
  in.close();
  const std::string lu = vider(in);
  CHECK(in.compactions_for_tests() > 0);
  CHECK_EQ(lu.size(), size_t{303});
  CHECK_EQ(lu.substr(300), std::string("FIN"));
}

TEST(web_html_input_stream_compaction_rebases_the_document_offset) {
  // REBASAGE (2) : `base_`, pour que pos() continue de rendre un décalage
  // DOCUMENT. Sans lui, pos() REPART EN ARRIÈRE à chaque compaction, et O3
  // tombe -- mais O3 seul ne dirait pas LAQUELLE des trois lignes manque.
  InputStream in;
  in.set_compact_at_for_tests(80);
  in.append(std::string(500, 'a'));
  in.close();
  size_t attendu = 0;
  for (int c = in.next(); c >= 0; c = in.next()) {
    ++attendu;
    CHECK_EQ(in.pos(), attendu);
  }
  CHECK(in.compactions_for_tests() > 0);
  CHECK_EQ(in.pos(), size_t{500});
}

TEST(web_html_input_stream_compaction_rebases_a_live_insertion_point) {
  // REBASAGE (3) : chaque entrée d'`insertion_points_`. OUBLIER LA TROISIÈME
  // EST LE MÊME DÉFAUT QUE (1), UNE COUCHE PLUS BAS.
  //
  // ⚠️ LA SEULE FORME OÙ IL EST DISCRIMINÉ, ET ELLE N'EST PAS CELLE QU'ON
  // CROIT. Une compaction ne peut PAS survenir en consommant pendant qu'un
  // point est vivant : rien ne consomme entre un push et son pop (§4.5), et
  // l'invariant `ip >= pos_` en dépend. Ce qui reste, et qui est exactement le
  // cas de production du J3, c'est DEUX ÉCRITURES SUCCESSIVES du même script
  // avec une compaction ENTRE LES DEUX -- déclenchée par la première, puisque
  // document.write() est l'autre chemin de croissance non bornée du tampon.
  // Sans le rebasage, la seconde écriture atterrit `drop` octets trop loin.
  InputStream in;
  in.append(std::string(70, 'a') + std::string(100, 'b'));
  for (int i = 0; i < 70; ++i) (void)in.next();     // pos_ = 70, aucune compaction
  CHECK_EQ(in.compactions_for_tests(), size_t{0});
  in.push_insertion_point();                        // ip = pos_ = 70
  in.set_compact_at_for_tests(65);                  // le seuil descend MAINTENANT
  CHECK(in.write_at_insertion_point("UN") == WriteOutcome::Written);
  CHECK(in.compactions_for_tests() > 0);            // sinon le cas ne prouve rien
  CHECK(in.write_at_insertion_point("DEUX") == WriteOutcome::Written);
  in.pop_insertion_point();
  in.close();
  CHECK_EQ(vider(in), std::string("UNDEUX") + std::string(100, 'b'));
}

TEST(web_html_input_stream_compaction_keeps_unconsume_working) {
  // LA MARGE DE RECONSOMMATION. « Reconsume in state X » est la respiration du
  // tokeniseur : compacter jusqu'à pos_ EXACTEMENT rendrait unconsume(1)
  // impossible juste après. La marge la couvre, et sa taille est justifiée
  // dans input_stream.hpp.
  //
  // ⚠️ ET IL FAUT S'ARRÊTER AU LENDEMAIN IMMÉDIAT D'UNE COMPACTION, PAS « QUELQUE
  // PART APRÈS ». Une rédaction consommait 400 octets d'affilée et tombait, par
  // hasard arithmétique, à 76 octets du dernier rebasage : la marge n'y servait
  // à rien, et la mutation `drop = pos_` -- compacter jusqu'à pos_ EXACTEMENT,
  // c'est-à-dire supprimer la marge -- SURVIVAIT à la campagne (M13). C'est
  // juste après le rebasage, et là seulement, que la marge est la seule chose
  // qui rende unconsume(1) possible.
  InputStream in;
  in.set_compact_at_for_tests(80);
  in.append(std::string(500, 'a') + "Z");
  in.close();
  while (in.compactions_for_tests() == 0) (void)in.next();
  const size_t p = in.pos();
  in.unconsume(1);
  CHECK_EQ(in.pos(), p - 1);
  CHECK_EQ(in.next(), int('a'));
  CHECK(in.compactions_for_tests() > 0);
  // Et la marge tient encore quatre compactions plus loin : ce n'est pas la
  // PREMIÈRE qui est un cas particulier.
  for (int k = 0; k < 4; ++k) {
    const size_t avant = in.compactions_for_tests();
    while (in.compactions_for_tests() == avant) (void)in.next();
    const size_t q = in.pos();
    in.unconsume(1);
    CHECK_EQ(in.pos(), q - 1);
    CHECK_EQ(in.next(), int('a'));
  }
}

TEST(web_html_input_stream_peek_past_the_end_is_not_the_end_of_the_document) {
  // ⚠️ -1 NE VEUT PAS DIRE « fin du document » : il faut lire closed() pour
  // trancher. Un tokeniseur qui ne le fait pas ÉCHOUE TOUTE COMPARAISON
  // MULTI-OCTETS À UNE FRONTIÈRE DE TRANCHE (`<!DOCTYPE`, `<!--`,
  // `</scr`+`ipt>`). C'est LE défaut classique d'un tokeniseur reprenable.
  InputStream in;
  in.append("<!");
  CHECK_EQ(in.peek(0), int('<'));
  CHECK_EQ(in.peek(1), int('!'));
  CHECK_EQ(in.peek(2), -1);
  CHECK(!in.closed());        // ... et pourtant le document n'est PAS fini
  in.append("--");
  CHECK_EQ(in.peek(2), int('-'));
  in.close();
  CHECK_EQ(in.peek(4), -1);
  CHECK(in.closed());         // MAINTENANT -1 veut dire la fin
}

TEST(web_html_input_stream_append_after_close_is_ignored_but_a_write_is_not) {
  // close() dit « plus rien ne VIENDRA » -- du réseau. Un document.write au
  // point d'insertion n'est pas du réseau : il vient du document lui-même, et
  // le WHATWG l'autorise pendant toute l'analyse. Confondre les deux gèlerait
  // le J3 sur une page dont le dernier script écrit.
  InputStream in;
  in.append("ab");
  in.close();
  in.append("IGNORE");
  in.push_insertion_point();
  CHECK(in.write_at_insertion_point("W") == WriteOutcome::Written);
  in.pop_insertion_point();
  CHECK_EQ(vider(in), std::string("Wab"));
}

TEST(web_html_parser_document_write_without_an_insertion_point_says_so) {
  // LA PORTE DE document.write(), branchée sur DomHost::set_write_hook() au J3.
  sshos::web::dom::Document doc;
  sshos::web::dom::Mutation mut(doc);
  HtmlParser p(mut, doc.root());
  CHECK(!p.has_insertion_point());
  CHECK(p.document_write("<b>x</b>") == WriteOutcome::NoInsertionPoint);
}

// ============================================================================
// TÂCHE 5 : les 77 états, les entités, les cinq ContentMode.
// ============================================================================

namespace {
// Tokenise en un bloc et rend le flux aplati : le même pilote qu'oracles::drive
// avec un plan vide, mais nommé ici pour que les cas se lisent.
std::vector<oracles::Flat> jetons(std::string_view doc) {
  return oracles::drive(doc, {}).tokens;
}
// Le texte des CharacterToken, concaténé en UTF-8.
// ⚠️ `sshos::encode_utf8()` (common/utf8.hpp), JAMAIS `th::show()`. Le `show()`
// du harnais est une représentation de DÉBOGAGE : il rend « U'A' » pour un
// ASCII imprimable et « U+00AC » sinon (tests/harness.hpp:107-120). Avec lui,
// `texte("&#65;")` rendrait la chaîne de six caractères « U'A' » et AUCUNE des
// quatorze assertions d'entités de cette étape ne pourrait passer, ni
// maintenant ni jamais. `encode_utf8()` est déjà dans le bloc Consomme de la
// tâche 2 ; le fichier gagne `#include "common/utf8.hpp"`.
std::string texte(std::string_view doc) {
  std::string s;
  for (const oracles::Flat& f : jetons(doc)) {
    if (f.kind == oracles::Kind::Character) s += sshos::encode_utf8(f.ch);
  }
  return s;
}
}  // namespace

TEST(web_html_tokenizer_has_seventy_seven_states) {
  // ⚠️ QUATRE-VINGTS DANS LA NORME, SOIXANTE-DIX-SEPT ICI. CdataSection,
  // CdataSectionBracket et CdataSectionEnd sont COUPÉS (décision 6) : la norme
  // n'y entre QUE si le nœud courant ajusté est dans un espace de noms
  // étranger, condition INATTEIGNABLE sans SVG ni MathML. Ce compte est le
  // seul endroit du dépôt où « WHATWG complet SAUF ces trois-là » est
  // exécutable ; sans lui, en ajouter un quatrième par erreur ne se verrait
  // nulle part.
  CHECK(static_cast<size_t>(html::TokState::NumericCharacterReferenceEnd) + 1 == size_t{77});
}

TEST(web_html_tokenizer_a_markup_declaration_split_by_a_slice_waits_for_more) {
  // LE DÉFAUT CLASSIQUE D'UN TOKENISEUR REPRENABLE : une comparaison
  // multi-octets qui ne lit pas closed(). Invisible si le corps arrivait d'un
  // bloc -- et c'est pourquoi kFeedSlice existe.
  oracles::FeedPlan un;
  un.slices = {3};   // « <!- » puis « -co » puis…
  const oracles::Run a = oracles::drive("<!--commentaire-->apres", un);
  CHECK(!a.stuck);
  CHECK_EQ(oracles::same_stream(oracles::drive("<!--commentaire-->apres", {}), a), std::string());
  const std::vector<oracles::Flat> t = jetons("<!--commentaire-->apres");
  REQUIRE(t.size() >= 1);
  CHECK(t[0].kind == oracles::Kind::Comment);
  CHECK_EQ(t[0].data, std::string("commentaire"));
  CHECK_EQ(t[0].offset, size_t{0});
  CHECK_EQ(t[0].end, size_t{18});
}

TEST(web_html_tokenizer_an_end_tag_split_by_a_slice_still_closes_rawtext) {
  // « </scr » + « ipt> » à cheval sur deux tranches. Le seul état qui le tient
  // est ScriptDataEndTagName, avec son « temporary buffer » en MEMBRE.
  const std::string doc = "<script>a</script>b";
  oracles::FeedPlan coupe;
  coupe.slices = {13, 2, 2, 2};
  const oracles::Run a = oracles::drive(doc, coupe);
  CHECK(!a.stuck);
  CHECK_EQ(oracles::same_stream(oracles::drive(doc, {}), a), std::string());
}

TEST(web_html_tokenizer_rawtext_keeps_a_foreign_tag_as_text) {
  // set_content_mode() est POSÉ PAR LE CONSTRUCTEUR D'ARBRE, jamais deviné ici.
  // Ce cas le pose à la main : le tokeniseur ne connaît pas la liste des
  // éléments concernés, et c'est ce qui rend les deux modules séparables.
  html::InputStream in;
  in.append("x</styl>y</style>z");
  in.close();
  html::Tokenizer tok(in);
  tok.set_content_mode(html::ContentMode::Rawtext, "style");
  Interrupt intr;
  std::string txt;
  std::string fermante;
  for (;;) {
    html::Token t;
    const html::Yield y = tok.next(t, intr);
    if (y != html::Yield::Token) break;
    if (const auto* c = std::get_if<html::CharacterToken>(&t)) {
      txt += static_cast<char>(c->ch);
    } else if (const auto* e = std::get_if<html::EndTagToken>(&t)) {
      fermante = e->name;
    }
  }
  // ⚠️ « x</styl>y » PUIS `z`, PAS SEULEMENT « x</styl>y » : `</styl>` (fausse
  // fermante, nom ≠ appropriate_end_tag_) reste du TEXTE et NE fait PAS sortir
  // du RAWTEXT -- vérifié par la boucle qui continue de lire ensuite `y`,
  // PUIS la VRAIE fermante `</style>`. Mais celle-ci, une fois trouvée, fait
  // repasser l'état à `Data` INCONDITIONNELLEMENT (norme WHATWG, « RAWTEXT end
  // tag name state » : sur `>` avec la fermante appropriée, « switch to the
  // data state and emit the current tag token » -- jamais un retour au mode
  // RAWTEXT). Le `z` qui suit est donc lu en Data, comme tout texte ordinaire
  // après un élément fermé, et cette boucle -- qui ne s'arrête pas à la
  // fermante -- le récolte aussi. Un tokeniseur qui laisserait `z` de côté
  // resterait à tort en RAWTEXT après la fermante réelle.
  CHECK_EQ(txt, std::string("x</styl>yz"));
  CHECK_EQ(fermante, std::string("style"));
}

TEST(web_html_tokenizer_script_data_survives_a_nested_script_tag) {
  // Les six états « double escaped » existent pour cette seule forme, et elle
  // est RÉELLE : c'est le motif de tous les scripts qui écrivent du HTML.
  // ⚠️ set_content_mode(ScriptData, "script") EST POSÉ À LA MAIN, COMME LE CAS
  // RAWTEXT CI-DESSUS -- ET C'EST CE QUI MANQUAIT ICI. Une première version de
  // ce cas pilotait par `jetons()` (donc par `oracles::drive()`, qui ne
  // bascule JAMAIS le mode de contenu -- il n'a aucun constructeur d'arbre
  // pour le faire) : `<script>` y restait une balise ORDINAIRE en Data, et
  // `<!--…-->` un COMMENTAIRE banal qui avale tout tel quel. Le cas passait
  // quand même, PAR COÏNCIDENCE -- dans un commentaire ordinaire, le
  // « <script>x</script> » imbriqué est de toute façon avalé comme du TEXTE
  // DE COMMENTAIRE, laissant UNE SEULE vraie fermante, le même résultat que
  // la forme correcte pour une raison totalement différente. Mesuré
  // (instrumentation de couverture, tâche 5) : cette version ne visitait
  // ALORS AUCUN des 27 états de la famille RCDATA/RAWTEXT/ScriptData -- le
  // fuzz d'`oracles::drive()` non plus, pour la même raison structurelle (voir
  // le rapport de tâche). Le texte du `<script>` ouvrant précède TOUJOURS le
  // changement de mode (c'est la balise ouvrante elle-même qui le déclenche,
  // en Data) : il n'entre donc pas dans le document soumis ici.
  // ⚠️ « </fake> » ET « x--y » NE SONT PAS DU REMPLISSAGE : sans eux, ce cas
  // ne visite ni ScriptDataEscapedEndTagOpen/EndTagName (une fermante qui NE
  // MATCHE PAS, rencontrée en simple échappement -- `</fake>` reste du texte
  // et NE fait PAS sortir de ScriptDataEscaped) ni
  // ScriptDataDoubleEscapedDash/DashDash (un `-` puis un second, en DOUBLE
  // échappement cette fois). Mesuré : sans eux, 4 des 27 états de la famille
  // RCDATA/RAWTEXT/ScriptData restaient hors de portée de toute la suite (les
  // quatre autres -- Rcdata et ses trois sous-états -- le sont par le cas RCDATA
  // dédié ci-dessous, pas par celui-ci).
  html::InputStream in;
  in.append("<!--</fake><script>x--y</script>--></script>fin");
  in.close();
  html::Tokenizer tok(in);
  tok.set_content_mode(html::ContentMode::ScriptData, "script");
  Interrupt intr;
  size_t fermantes_script = 0;
  std::string texte_lu;
  for (;;) {
    html::Token t;
    const html::Yield y = tok.next(t, intr);
    if (y != html::Yield::Token) break;
    if (const auto* e = std::get_if<html::EndTagToken>(&t)) {
      if (e->name == "script") ++fermantes_script;
    } else if (const auto* c = std::get_if<html::CharacterToken>(&t)) {
      texte_lu += static_cast<char>(c->ch);
    }
  }
  CHECK_EQ(fermantes_script, size_t{1});   // UNE seule, la vraie -- pas la nichee
  // Tout le reste ressort en TEXTE : `</fake>`, le `<script>` imbriqué et sa
  // propre fermante ne (dé)clenchent rien -- c'est exactement ce que le
  // double échappement existe pour garantir.
  CHECK_EQ(texte_lu, std::string("<!--</fake><script>x--y</script>-->fin"));
}

TEST(web_html_tokenizer_rcdata_resolves_entities_but_not_tags) {
  // ⚠️ RCDATA, PAS RAWTEXT : LA SEULE DIFFÉRENCE OBSERVABLE EST QUE LES
  // RÉFÉRENCES DE CARACTÈRES Y SONT RÉSOLUES (title, textarea) ALORS QU'ELLES
  // NE LE SONT PAS EN RAWTEXT (style, xmp, iframe, noscript…) -- la norme
  // route les deux par LE MÊME return_state_ mécanisme, mais seul RCDATA
  // atteint `CharacterReference`. Couverture (tâche 5) : Rcdata,
  // RcdataLessThanSign, RcdataEndTagOpen, RcdataEndTagName n'étaient visités
  // par AUCUN cas ni par le fuzz avant celui-ci.
  html::InputStream in;
  in.append("a &amp; </titl>b</title>c");
  in.close();
  html::Tokenizer tok(in);
  tok.set_content_mode(html::ContentMode::Rcdata, "title");
  Interrupt intr;
  std::string txt;
  std::string fermante;
  for (;;) {
    html::Token t;
    const html::Yield y = tok.next(t, intr);
    if (y != html::Yield::Token) break;
    if (const auto* c = std::get_if<html::CharacterToken>(&t)) {
      txt += sshos::encode_utf8(c->ch);
    } else if (const auto* e = std::get_if<html::EndTagToken>(&t)) {
      fermante = e->name;
    }
  }
  // « …bc », PAS SEULEMENT « …b » : comme pour RAWTEXT ci-dessus, la vraie
  // fermante `</title>` fait TOUJOURS repasser l'état en Data (norme WHATWG,
  // jamais un retour au mode RCDATA), donc le `c` qui suit est lu en Data,
  // comme tout texte ordinaire après un élément fermé.
  CHECK_EQ(txt, std::string("a & </titl>bc"));   // &amp; RÉSOLUE, </titl> pas fermante
  CHECK_EQ(fermante, std::string("title"));
  CHECK(tok.state_for_tests() == html::TokState::Data);   // repasse en Data
}

TEST(web_html_tokenizer_plaintext_never_leaves_its_state) {
  html::InputStream in;
  in.append("<b>tout ceci</b> est du texte");
  in.close();
  html::Tokenizer tok(in);
  tok.set_content_mode(html::ContentMode::Plaintext, "");
  Interrupt intr;
  std::string txt;
  for (;;) {
    html::Token t;
    if (tok.next(t, intr) != html::Yield::Token) break;
    if (const auto* c = std::get_if<html::CharacterToken>(&t)) txt += static_cast<char>(c->ch);
  }
  CHECK_EQ(txt, std::string("<b>tout ceci</b> est du texte"));
  CHECK(tok.state_for_tests() == html::TokState::Plaintext);
}

TEST(web_html_tokenizer_state_for_tests_names_where_it_stopped) {
  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR. Un `state()`
  // nu aurait échappé aux DEUX passages de balayage.py, comme
  // vt::Parser::state() y échappe aujourd'hui. Ce cas est le lecteur qui
  // justifie le suffixe.
  html::InputStream in;
  in.append("<div ");   // PAS de close() : le flux n'est pas fini
  html::Tokenizer tok(in);
  Interrupt intr;
  html::Token t;
  CHECK(tok.next(t, intr) == html::Yield::NeedInput);
  CHECK(tok.state_for_tests() == html::TokState::BeforeAttributeName);
}

TEST(web_html_entities_the_table_is_complete_and_sorted) {
  // ⚠️ LE COMPTE EN DUR EST LA GARDE : un entities.json tronqué, ou une page
  // d'erreur renommée .json, produirait une table courte et le tokeniseur
  // passerait au vert en résolvant MOINS d'entités.
  CHECK_EQ(html::entities::kTable.size(), size_t{2231});
  CHECK_EQ(html::entities::kCount, size_t{2231});
  bool trie = true;
  size_t plus_long = 0;
  for (size_t i = 0; i < html::entities::kTable.size(); ++i) {
    plus_long = std::max(plus_long, html::entities::kTable[i].name.size());
    if (i > 0 && !(html::entities::kTable[i - 1].name < html::entities::kTable[i].name)) {
      trie = false;
    }
  }
  CHECK(trie);   // sans le tri, la dichotomie rend n'importe quoi, en silence
  CHECK_EQ(plus_long, html::entities::kMaxNameBytes);
  const auto* amp = html::entities::find("amp;");
  REQUIRE(amp != nullptr);
  CHECK_EQ(amp->a, U'&');
  CHECK(html::entities::find("pasuneentite;") == nullptr);
  CHECK(html::entities::has_prefix("Counter"));
  CHECK(!html::entities::has_prefix("zzzz"));
}

TEST(web_html_entities_the_longest_prefix_wins_and_notit_is_the_trap) {
  // `&notit;` rend « ¬it; » -- la référence `&not` SANS point-virgule gagne, et
  // c'est la norme. Un tokeniseur qui exige le point-virgule casse des pages
  // réelles ; un tokeniseur qui l'ignore casse `&lang;` vs `&lang`. LES DEUX.
  CHECK_EQ(texte("&notit;"), std::string("\xC2\xACit;"));
  CHECK_EQ(texte("&not"), std::string("\xC2\xAC"));
  CHECK_EQ(texte("&amp;x"), std::string("&x"));
  CHECK_EQ(texte("&amp x"), std::string("& x"));
  CHECK_EQ(texte("&lang;"), std::string("\xE2\x9F\xA8"));
  CHECK_EQ(texte("&lang"), std::string("&lang"));   // pas d'entité `lang` sans `;`
  CHECK_EQ(texte("&unknown;"), std::string("&unknown;"));
}

TEST(web_html_entities_in_an_attribute_follow_the_attribute_rule) {
  // DANS UN ATTRIBUT, une référence sans point-virgule suivie de `=` ou d'un
  // alphanumérique n'est PAS résolue : c'est la seule différence de la norme
  // entre le texte et les attributs, et elle existe pour les URL héritées.
  // ⚠️ `&notit;` EN EST UN CAS, PAS UNE EXCEPTION : le plus long préfixe
  // RÉELLEMENT dans la table est `not` (« notit » n'est le début d'aucune
  // entrée -- ni `notin;`, ni `notni;`, rien) ; le caractère qui suit
  // IMMÉDIATEMENT ce préfixe dans le flux est `i`, alphanumérique, et le `;`
  // trois octets plus loin n'y change rien -- la règle regarde le caractère
  // qui suit le préfixe RETENU, pas un `;` plus lointain. C'est exactement le
  // garde-fou historique (« &notice=1 » dans une URL ne doit pas devenir
  // « ¬ice=1 ») : `&notit;` reste donc littéral dans un attribut, alors que
  // `texte("&notit;")` (hors attribut, cas ci-dessus) résout bien `¬` + `it;`
  // -- LA MÊME chaîne, DEUX résultats, et c'est la règle qui le veut.
  const std::vector<oracles::Flat> t = jetons("<p a=\"&amp;\" b='&notit;' c=x&amp=y>");
  REQUIRE(t.size() >= 1);
  REQUIRE_EQ(t[0].attrs.size(), size_t{3});
  CHECK_EQ(t[0].attrs[0].second, std::string("&"));
  CHECK_EQ(t[0].attrs[1].second, std::string("&notit;"));
  CHECK_EQ(t[0].attrs[2].second, std::string("x&amp=y"));
}

TEST(web_html_tokenizer_numeric_references_take_their_five_fixups) {
  CHECK_EQ(texte("&#65;"), std::string("A"));
  CHECK_EQ(texte("&#x41;"), std::string("A"));
  // ⚠️ LA PLAGE C1 PASSE PAR LA TABLE windows-1252, ET C'EST LA NORME : la
  // MÊME table que celle de web/text, appelée et non recopiée.
  CHECK_EQ(texte("&#128;"), std::string("\xE2\x82\xAC"));  // U+20AC
  CHECK_EQ(texte("&#0;"), std::string("\xEF\xBF\xBD"));    // U+FFFD
  CHECK_EQ(texte("&#xD800;"), std::string("\xEF\xBF\xBD"));
  CHECK_EQ(texte("&#x110000;"), std::string("\xEF\xBF\xBD"));
}

TEST(web_html_tokenizer_a_doctype_records_what_the_quirks_mode_will_read) {
  // ⚠️ public_id / system_id / force_quirks SONT DES ORPHELINES DÉCLARÉES
  // (§15.1, n° 11) : leur lecteur est le mode quirks de la cascade, au J4. Ils
  // sont posés MAINTENANT parce qu'ils sont le RÉSULTAT de sept transitions du
  // tokeniseur -- ne pas les poser, c'est ne pas écrire ces sept transitions,
  // et rien ne les redemandera au J4. Ils sont VÉRIFIÉS sans être lus.
  const std::vector<oracles::Flat> t =
      jetons("<!DOCTYPE html PUBLIC \"-//W3C//DTD HTML 4.01//EN\" \"http://x/y.dtd\">");
  REQUIRE(t.size() >= 1);
  CHECK(t[0].kind == oracles::Kind::Doctype);
  CHECK_EQ(t[0].name, std::string("html"));
  CHECK_EQ(t[0].public_id, std::string("-//W3C//DTD HTML 4.01//EN"));
  CHECK_EQ(t[0].system_id, std::string("http://x/y.dtd"));
  CHECK(!t[0].force_quirks);
  const std::vector<oracles::Flat> b = jetons("<!DOCTYPE>");
  REQUIRE(b.size() >= 1);
  CHECK(b[0].force_quirks);   // un DOCTYPE sans nom force le mode quirks
}

TEST(web_html_tokenizer_a_duplicate_attribute_keeps_the_first) {
  // La règle WHATWG, et c'est elle qui rend l'ORDRE des attributs observable :
  // c'est aussi pourquoi Slot::attrs est un vector et pas une map.
  const std::vector<oracles::Flat> t = jetons("<p id=un id=deux class=c>");
  REQUIRE(t.size() >= 1);
  REQUIRE_EQ(t[0].attrs.size(), size_t{2});
  CHECK_EQ(t[0].attrs[0].first, std::string("id"));
  CHECK_EQ(t[0].attrs[0].second, std::string("un"));
  CHECK_EQ(t[0].attrs[1].first, std::string("class"));
}

// ----------------------------------------------------------------------------
// LE PLAFOND D'ATTRIBUTS -- LE DÉNI DE SERVICE SUR DU HTML ORDINAIRE.
// ----------------------------------------------------------------------------

// ⚠️ MESURÉ PAR LA REVUE FINALE AVANT LE CORRECTIF : `<a x0 … x39999>`, 273 Ko,
// **9 742 ms**, pire intervalle entre deux consultations d'`Interrupt`
// **9 723,9 ms** contre un budget de 100 ms -- tout dans un seul `step()`,
// APRÈS le `poll()`, donc INARRÊTABLE (`Stop` n'aboutit pas, la fenêtre gèle).
// Après : **12,8 ms**, et le coût est linéaire.
//
// ⚠️ IL ASSERTE LE COMPTE, PAS LA DURÉE. Le plafond est la seule moitié
// OBSERVABLE du correctif ; la déduplication passée de O(N²) à O(N) est une
// ÉQUIVALENCE exacte (mêmes attributs, même ordre) et est DÉCLARÉE non
// discriminée par une assertion -- elle l'est par la mesure ci-dessus.
// ⚠️ LA FILE DE JETONS ÉTAIT LE SEUL TAMPON DE LA CHAÎNE SANS PLAFOND À LUI.
// `Loader::kMaxFileBytes` (8 Mio), `Document::kMaxNodes` (2^20),
// `InputStream::kMaxWrittenBytes` (8 Mio), `entities::kMaxNameBytes` (32) :
// tout ce qui entoure le tokeniseur est borné. `out_`, non -- et
// `emit_literal()` y pousse UN `html::Token` de 128 octets PAR OCTET, tous
// d'un coup, AVANT que `next()` n'en rende un seul. Mesuré par la revue
// finale : `<title></` + 4 Mo de `a` -> **+534 Mo de RSS** ; `&` + 4 Mo
// d'alphanumériques -> **+401 Mo**, contre `RLIMIT_AS` = 2 Gio. Après :
// **+11,7 Mo** et **+11,2 Mo** (le tampon d'entrée de 4 Mo et le document).
//
// ⚠️ IL ASSERTE LA PROFONDEUR DE LA FILE, PAS LE RSS. Un `CHECK` sur la
// mémoire du processus serait une horloge déguisée ; `max_queued_tokens_
// for_tests()` compte le dégât lui-même.
// LE THÉORÈME DE STABILITÉ N'ÉTAIT GARDÉ QUE PAR UN `assert`, DONC PAR RIEN
// DANS LE BINAIRE LIVRÉ (`-DNDEBUG`). La séquence ci-dessous n'utilise QUE des
// méthodes publiques, sans précondition énoncée, et faisait déborder
// `ip -= drop` en silence : l'abandon arrivait trois appels plus loin, sous la
// forme d'un `basic_string::replace: __pos (which is 18446744073709551480)`
// que rien n'attrape dans web/engine -- le moteur `terminate()`.
//
// ⚠️ CE CAS NE PEUT PAS TOURNER SOUS Debug : l'`assert` y mord, et c'est ce
// qu'on veut -- en Debug la violation est nommée là où elle naît. Il assert
// donc la propriété qui vaut EN RELEASE : la compaction ne rend jamais un
// `pos()` incohérent, et l'écriture qui suit ne jette pas.
// ⚠️ L'atteignabilité est NULLE au J2 (HtmlParser ne consomme jamais entre un
// push et son pop) ; c'est le modèle WHATWG du J5a -- `document.write`
// tokenise JUSQU'AU point d'insertion -- qui produira cette séquence.
#ifdef NDEBUG
TEST(web_html_input_stream_a_consumed_insertion_point_never_underflows) {
  InputStream is;
  is.set_compact_at_for_tests(64);
  is.append(std::string(300, 'x'));
  is.push_insertion_point();
  for (int i = 0; i < 200; ++i) (void)is.next();   // ON CONSOMME PAR-DESSUS
  CHECK_EQ(is.pos(), size_t(200));
  // Sans la saturation : std::out_of_range, non attrapé, terminate().
  const dom::WriteOutcome w = is.write_at_insertion_point("Z");
  CHECK(w == dom::WriteOutcome::Written);
  // ON EST ARRIVÉ ICI : rien n'a jeté, et le tampon reste cohérent.
  CHECK(is.pos() <= size_t(301));
}
#endif

TEST(web_html_tokenizer_never_queues_the_whole_document) {
  // (a) LA FAMILLE *EndTagName : une fermante qui ne peut plus correspondre.
  {
    html::InputStream in;
    std::string src = "</";
    src.append(20000, 'a');
    in.append(src);
    in.close();
    html::Tokenizer tok(in);
    tok.set_content_mode(html::ContentMode::Rcdata, "title");
    Interrupt none;
    html::Token t;
    size_t vus = 0;
    while (tok.next(t, none) == html::Yield::Token) ++vus;
    CHECK(vus > size_t(20000));                        // rien n'est perdu
    CHECK(tok.max_queued_tokens_for_tests() < size_t(64));
  }
  // (b) LA FAMILLE AmbiguousAmpersand : `&` suivi d'alphanumériques.
  {
    html::InputStream in;
    std::string src = "&";
    src.append(20000, 'z');
    in.append(src);
    in.close();
    html::Tokenizer tok(in);
    Interrupt none;
    html::Token t;
    size_t vus = 0;
    while (tok.next(t, none) == html::Yield::Token) ++vus;
    CHECK(vus > size_t(20000));
    CHECK(tok.max_queued_tokens_for_tests() < size_t(64));
  }
}

TEST(web_html_tokenizer_caps_the_number_of_attributes_on_one_tag) {
  std::string src = "<a";
  for (int i = 0; i < 400; ++i) { src += " x"; src += std::to_string(i); }
  src += ">t";
  const std::vector<oracles::Flat> t = jetons(src);
  REQUIRE(t.size() >= 1);
  // (1) LE PLAFOND MORD : 400 demandés, 256 gardés.
  CHECK_EQ(t[0].attrs.size(), size_t{256});
  // (2) LES 256 GARDÉS SONT LES PREMIERS, DANS L'ORDRE -- « le premier gagne »
  //     vaut aussi pour le débordement.
  CHECK_EQ(t[0].attrs[0].first, std::string("x0"));
  CHECK_EQ(t[0].attrs[255].first, std::string("x255"));
  // (3) ET LA SYNTAXE RESTE SUIVIE APRÈS LE PLAFOND : le `>` est trouvé au bon
  //     endroit et le texte qui suit est bien du texte. Sans le seau, les
  //     attributs excédentaires écraseraient le DERNIER créneau gardé.
  CHECK_EQ(t[0].name, std::string("a"));
  bool texte = false;
  for (const oracles::Flat& f : t) {
    if (f.kind == oracles::Kind::Character && f.ch == U't') texte = true;
  }
  CHECK(texte);
}

TEST(web_html_tokenizer_polls_interrupt_once_par_octet_consomme) {
  // ⚠️ UNE FOIS PAR OCTET CONSOMMÉ, PAS UNE FOIS PAR JETON ÉMIS. Trois familles
  // d'états peuvent avaler 8 Mio SANS produire un seul jeton
  // (RAWTEXT/ScriptData, Comment, BogusComment) ; un poll() par jeton ne les
  // couvrirait pas du tout. Le cas ci-dessous EST une de ces trois familles.
  html::InputStream in;
  in.append("<!--" + std::string(100000, 'x') + "-->");
  in.close();
  html::Tokenizer tok(in);
  size_t consultations = 0;
  Interrupt intr([&] { ++consultations; return false; });
  for (;;) {
    html::Token t;
    if (tok.next(t, intr) == html::Yield::Done) break;
  }
  // 100 008 octets / kPollInterval = ~390 consultations. La borne basse suffit :
  // c'est l'ordre de grandeur qui distingue « par octet » de « par jeton »
  // (lequel en donnerait DEUX pour ce document).
  CHECK(consultations > 100u);
}

TEST(web_html_tokenizer_an_interruption_leaves_the_state_resumable) {
  const std::string doc = "<!--" + std::string(5000, 'y') + "--><p>a</p>";
  oracles::FeedPlan hache;
  hache.interrupt_always = true;
  const oracles::Run a = oracles::drive(doc, hache);
  CHECK(a.interruptions > 0);
  CHECK_EQ(oracles::same_stream(oracles::drive(doc, {}), a), std::string());
}

// ============================================================================
// TÂCHE 9 : <script> -- LA SUSPENSION RÉELLE.
// ============================================================================

namespace {
// Alimente TOUT le document d'un coup, puis clôt : la queue après le
// <script> est donc DÉJÀ en tampon et NON CONSOMMÉE quand la suspension
// arrive -- c'est la seule forme où le point d'insertion a un ailleurs où
// se tromper (oracle O2).
void feed_whole(html::HtmlParser& p, std::string_view doc) {
  p.append(doc);
  p.close();
}
}  // namespace

TEST(web_html_parser_suspends_on_a_script_and_names_what_it_carries) {
  // ⚠️ RÉUTILISE `serialize_tree()` DÉJÀ POSÉE PLUS HAUT DANS CE FICHIER
  // (tâche 2) : le pseudocode du brief en redéfinissait une seconde,
  // homonyme et de MÊME arité -- une redéfinition dans la même unité de
  // traduction, refusée à la compilation. Divergence déclarée, rapport de
  // tâche 9.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<p>a<script src=\"\">W</script>b</p>");

  Interrupt in;
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK(p.suspended());
  CHECK_EQ(p.pending_script().text, std::string("W"));
  // `element` EST POSÉ, et c'est l'entrée n° 12 de l'inventaire du §15.1 :
  // seul l'instant où le script est rencontré sait OÙ il était.
  REQUIRE(p.pending_script().element.valid());
  CHECK(doc.alive(p.pending_script().element));
  CHECK_EQ(std::string(doc.local_name(p.pending_script().element).value_or("?")),
           std::string("script"));
  // `src` est PORTÉ, jamais suivi (§14.2, J5a). Vide ici parce que
  // l'attribut est vide, pas parce qu'on l'ignore -- le cas suivant le
  // distingue.
  CHECK_EQ(p.pending_script().src, std::string(""));
  // LE POINT D'INSERTION EST OUVERT PENDANT LA SUSPENSION, et c'est lui
  // qui donne à push_insertion_point() son premier appelant de production.
  CHECK(p.has_insertion_point());
}

TEST(web_html_parser_carries_the_src_of_a_script_it_will_never_fetch) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<script src=\"a.js\"></script>");
  Interrupt in;
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  // SANS CE CHAMP, un <script src> serait indistinguable d'un <script>
  // vide : un silence là où la doctrine du module exige un refus nommé.
  CHECK_EQ(p.pending_script().src, std::string("a.js"));
  CHECK_EQ(p.pending_script().text, std::string(""));
}

TEST(web_html_parser_refuses_to_pump_while_suspended) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<p>a<script>W</script>b</p>");

  Interrupt in;
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK_EQ(p.reentry_refusals_for_tests(), size_t(0));

  // TROIS POMPES DE TROP, ET AUCUNE NE CONSOMME UN OCTET : un
  // resume_after_script() oublié devient VISIBLE au lieu d'être un gel
  // silencieux.
  for (int i = 0; i < 3; ++i) CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK_EQ(p.reentry_refusals_for_tests(), size_t(3));

  p.resume_after_script();
  while (p.pump(in) != html::ParseStatus::Done) { /* jusqu'au bout */ }

  // ET LA PREUVE QU'AUCUN OCTET N'A ÉTÉ MANGÉ : l'arbre est celui d'une
  // analyse sans les trois pompes de trop. Compter les refus ne suffirait
  // pas -- un compteur peut monter pendant qu'on consomme.
  dom::Document temoin;
  dom::Mutation mut2(temoin);
  html::HtmlParser q(mut2, temoin.root());
  feed_whole(q, "<p>a<script>W</script>b</p>");
  Interrupt in2;
  CHECK(q.pump(in2) == html::ParseStatus::AwaitingScript);
  q.resume_after_script();
  while (q.pump(in2) != html::ParseStatus::Done) { /* jusqu'au bout */ }

  CHECK_EQ(serialize_tree(doc, doc.root()), serialize_tree(temoin, temoin.root()));
}

TEST(web_html_parser_leaves_no_insertion_point_behind) {
  // LA PROPRIÉTÉ OBSERVABLE SANS INTERPRÈTE (§7.5) : après une analyse
  // complète d'une page à DEUX <script>, has_insertion_point() est FAUX.
  // Un pop oublié fuirait ici, et le document.write du script suivant
  // atterrirait au mauvais endroit -- au J3, en silence.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<p>un<script>A</script>deux<script>B</script>trois</p>");

  Interrupt in;
  int suspensions = 0;
  for (;;) {
    const html::ParseStatus s = p.pump(in);
    if (s == html::ParseStatus::Done) break;
    if (s == html::ParseStatus::AwaitingScript) { ++suspensions; p.resume_after_script(); }
  }
  CHECK_EQ(suspensions, 2);
  CHECK(!p.suspended());
  CHECK(!p.has_insertion_point());
}

TEST(web_html_parser_a_resume_without_a_suspension_changes_nothing) {
  // DISCRIMINE LA GARDE `if (!suspended_) return;` DE resume_after_script().
  // Sans elle, ce second appel dépile un point d'insertion qui n'est pas le
  // sien -- sur une PILE, c'est celui du script ENGLOBANT qui disparaît.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<script>A</script>");
  Interrupt in;
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  p.resume_after_script();
  p.resume_after_script();   // celui de trop
  p.resume_after_script();   // et encore un
  CHECK(!p.has_insertion_point());
  while (p.pump(in) != html::ParseStatus::Done) { /* jusqu'au bout */ }
  CHECK(!p.has_insertion_point());
}

TEST(web_html_parser_refuses_a_write_from_inside_its_own_pump) {
  // LA THÈSE DU §4.5, RENDUE MÉCANIQUE : pump() n'est JAMAIS réentrée, donc
  // une écriture qui viendrait de l'intérieur n'a pas de point d'insertion
  // à elle. Le seul appelant possible au J2 est un cas ; au J3 ce sera un
  // script, qui s'exécute APRÈS le retour de pump(), jamais dedans.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  feed_whole(p, "<p>a</p>");
  // HORS analyse et HORS suspension : aucun point d'insertion ouvert.
  CHECK(p.document_write("<b>x</b>") == dom::WriteOutcome::NoInsertionPoint);

  // PENDANT une suspension : accepté, et c'est la porte du J3.
  dom::Document d2;
  dom::Mutation m2(d2);
  html::HtmlParser q(m2, d2.root());
  feed_whole(q, "<p>a<script>W</script>b</p>");
  Interrupt in;
  CHECK(q.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK(q.document_write("<b>x</b>") == dom::WriteOutcome::Written);
}

TEST(web_html_a_script_end_tag_split_across_two_slices_still_closes_it) {
  // LE DÉFAUT CLASSIQUE D'UN TOKENISEUR REPRENABLE : `</scr` + `ipt>` à
  // cheval sur deux append(). peek() rend -1 à la frontière, et -1 ne veut
  // PAS dire « fin du document » tant que closed() est faux.
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  Interrupt in;
  p.append("<p>a<script>W</scr");
  CHECK(p.pump(in) == html::ParseStatus::NeedInput);
  p.append("ipt>b</p>");
  p.close();
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  CHECK_EQ(p.pending_script().text, std::string("W"));
  p.resume_after_script();
  while (p.pump(in) != html::ParseStatus::Done) { /* jusqu'au bout */ }
  // « b » est bien SORTI du script : il est du texte, pas du corps de W.
  CHECK(serialize_tree(doc, doc.root()).find("\"b\"") != std::string::npos);
}

// LA SURVIVANTE DE LA CAMPAGNE DU JALON (tâche 12, mutation M11bis) DEVENUE
// UN CAS. Retirer `tb_.revalidate_open_elements();` de
// `HtmlParser::resume_after_script()` ne faisait échouer AUCUN des 362 cas
// `web_` : la méthode avait son cas direct (…tree_revalidate_pops_the_dead_
// handles_only, tâche 6) mais son APPEL depuis le chemin de reprise n'en
// avait aucun. Une orpheline déclarée dont l'appelant existe n'est pas
// couverte pour autant.
//
// ⚠️ CE CAS N'ATTEND PAS LE J3 POUR EXISTER. Ce qu'il faut, c'est un élément
// que la pile d'éléments ouverts tient ET qui meurt PENDANT la suspension.
// Le J3 le fera avec `parentNode.removeChild(this)` ; ici on passe par la
// MÊME PORTE (`Mutation::destroy()`), qui est exactement celle que
// `DomHost` prêtera au script -- pas une simulation, le vrai verbe.
TEST(web_html_parser_resuming_drops_the_open_elements_that_died_meanwhile) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  p.append("<div><span><script>x</script>");

  Interrupt in;
  CHECK(p.pump(in) == html::ParseStatus::AwaitingScript);
  REQUIRE(p.suspended());
  const size_t avant = p.tree_builder().open_elements_for_tests();
  CHECK(avant >= 3);   // html, body, div, span au moins

  // ON TUE `span` PAR LA PORTE -- L'ÉLÉMENT LE PLUS PROFOND ENCORE OUVERT.
  // ⚠️ ET C'EST `span`, PAS `div`, POUR UNE RAISON MESURÉE, PAS PAR GOÛT :
  // `Mutation::destroy()` LAISSE LES ENFANTS VIVANTS, seulement détachés
  // (« LES ENFANTS SURVIVENT, DÉTACHÉS », mutation.cpp) -- tuer `div`
  // laisse donc `span` VIVANT au SOMMET de la pile, et le balayage de
  // `revalidate_open_elements()`, qui s'arrête au premier vivant EN PARTANT
  // DU SOMMET, ne dépile alors rien du tout. Écrit ici parce que le
  // commentaire de `revalidate_open_elements()` (tree_builder.cpp) affirme
  // l'inverse -- « retirer un élément détache tout son sous-arbre, donc tout
  // ce qui est au-dessus de lui dans la pile est mort aussi » -- et que la
  // première rédaction de ce cas, écrite sur cette phrase, était verte avec
  // l'appel retiré comme sans lui.
  const dom::NodeId div = *doc.first_child(doc.body());
  CHECK_EQ(std::string(doc.local_name(div).value_or("?")), std::string("div"));
  const dom::NodeId span = *doc.first_child(div);
  CHECK_EQ(std::string(doc.local_name(span).value_or("?")), std::string("span"));
  CHECK(mut.destroy(span));
  CHECK(!doc.alive(span));
  CHECK(doc.alive(div));
  // LA PILE N'A PAS ENCORE BOUGÉ -- sans cette moitié, le cas ne saurait pas
  // dire si c'est `destroy()` ou `resume_after_script()` qui dépile, et il
  // resterait vert avec l'appel retiré.
  CHECK_EQ(p.tree_builder().open_elements_for_tests(), avant);

  p.resume_after_script();

  const size_t apres = p.tree_builder().open_elements_for_tests();
  CHECK(apres < avant);
  // ET ELLE S'ARRÊTE AU PREMIER VIVANT : <body> et <html> tiennent encore.
  CHECK(apres >= 2);
  CHECK(doc.alive(doc.body()));
}
