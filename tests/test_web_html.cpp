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
// ⚠️ CE PILOTE EST NU : il n'honore aucune `Action` autre que `Stop`, parce que
// `Action` n'en a que deux à cette tâche. LA TÂCHE 6 DOIT REVENIR ICI et lui
// faire traiter `Action::SwitchTokenizer` (`tok.set_content_mode(tb.requested_mode(),
// tb.requested_end_tag())`), sans quoi `<title>a<b>c</title>` se tokeniserait ici
// autrement que dans `HtmlParser` -- deux autorités sur le même état, et les six
// cas de cette section mentiraient sur ce que le moteur fait vraiment.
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
    if (!arrete && tb.accept(t) == TreeBuilder::Action::Stop) arrete = true;
    if (std::holds_alternative<EofToken>(t)) break;
  }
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
  sshos::web::dom::Document d;
  sshos::web::dom::Mutation m(d);
  build_tree("<i><u>a<body>b</u>c", d, m);
  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<head>()<body>(<i>(<u>(\"a\"))\"b\"\"c\")))"));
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
