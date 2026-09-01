#include "web/html/input_stream.hpp"
#include "web/html/parser.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "common/utf8.hpp"
#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/interrupt.hpp"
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

TEST(web_html_tokenizer_drops_an_attribute_with_no_name_and_reads_a_form_feed) {
  // ⚠️ DEUX GARDES QUE LE CONSTAT I3 DE LA REVUE A TROUVÉES À DÉCOUVERT.
  //
  // 1. UN ATTRIBUT SANS NOM EST JETÉ. `<p ="x">` est du balisage réel et mal
  //    formé : `BeforeAttributeName` voit `=`, ouvre un `Attribute` vide, puis
  //    `AttributeName` bascule aussitôt sur la valeur. Sans `if (a.name.empty())
  //    continue;` dans dedupe(), `set_attr(e, "", "x")` pose dans le DOM un
  //    attribut SANS NOM, que rien ne peut plus ni lire ni écraser.
  const Flux f = tokenize_all("<p =\"x\" id=vrai>t</p>");
  CHECK_EQ(joined(f.jetons), std::string("<p id=vrai>|'t'|</p>|EOF|"));

  // 2. LE SAUT DE PAGE EST UN BLANC POUR LA NORME, au même titre que l'espace
  //    et la tabulation. Sans `'\f'` dans `is_space()`, il est avalé DANS le nom
  //    de l'attribut qui suit, et `<a\fhref=x>` produit un attribut nommé
  //    « \fhref » -- illisible et invisible.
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

TEST(web_html_tokenizer_swallows_a_doctype_and_never_paints_it) {
  // ⚠️ PAS DE CommentToken NI DE DoctypeToken À CETTE TÂCHE (tâches 5 et 6,
  // avec leurs sept transitions de récupération et les champs public/system).
  // `<!…>` est AVALÉ : un fichier .html ordinaire commence par un DOCTYPE, et
  // sans cet état il sortirait à l'écran comme du texte. L'avaler n'est PAS un
  // bouchon -- c'est l'état BogusComment de la norme, privé de son jeton.
  const Flux f = tokenize_all("<!DOCTYPE html>\n<p>a</p>");
  CHECK_EQ(joined(f.jetons), std::string("'\n'|<p>|'a'|</p>|EOF|"));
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
