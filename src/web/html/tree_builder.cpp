#include "web/html/tree_builder.hpp"

#include <string>

#include "common/utf8.hpp"

namespace sshos::web::html {

namespace {

// LES QUATORZE ÉLÉMENTS VIDES du §7.4, règle 2.
[[nodiscard]] bool is_void(std::string_view n) {
  return n == "area" || n == "base" || n == "br" || n == "col" || n == "embed" ||
         n == "hr" || n == "img" || n == "input" || n == "link" || n == "meta" ||
         n == "param" || n == "source" || n == "track" || n == "wbr";
}

// CE QUI VA DANS <head> tant que <body> n'est pas ouvert. `template` n'y est
// PAS : il est hors périmètre DÉFINITIF (§14.1), pas reporté.
[[nodiscard]] bool is_head_element(std::string_view n) {
  return n == "base" || n == "basefont" || n == "bgsound" || n == "link" ||
         n == "meta" || n == "noscript" || n == "script" || n == "style" ||
         n == "title";
}

[[nodiscard]] bool is_heading(std::string_view n) {
  return n.size() == 2 && n[0] == 'h' && n[1] >= '1' && n[1] <= '6';
}

// LA BORNE DE PORTÉE, ET C'EST ELLE QUI SAUVE LES LISTES IMBRIQUÉES.
// Sans elle, close_open("li") balaie toute la pile et le <li> d'une liste
// INTÉRIEURE ferme le <li> de l'EXTÉRIEURE : la liste extérieure se referme
// au premier élément de l'intérieure et TOUTE LA SUITE DU DOCUMENT remonte
// d'un niveau. C'est la version minimale de « have an element in list item
// scope » de la norme.
// Cas : web_html_tree_the_three_auto_closures, quatrième assertion.
[[nodiscard]] bool is_scope_boundary(std::string_view n) {
  return n == "html" || n == "body" || n == "ul" || n == "ol" || n == "dl" ||
         n == "li" || n == "blockquote" || n == "div" || n == "table" ||
         n == "td" || n == "th";
}

[[nodiscard]] bool is_html_space(char32_t c) {
  return c == 0x09 || c == 0x0A || c == 0x0C || c == 0x0D || c == 0x20;
}

// ⚠️ IL N'Y A NI `charset_param()` NI `ascii_iequals()` DANS CE FICHIER, ET
// C'EST DÉLIBÉRÉ. Une première rédaction les y écrivait, en double de ceux de
// `web/text/sniff.cpp` (tâche 3) -- exactement la duplication que le
// commentaire d'`encoding_of_meta()` dit exister pour empêcher : « sans cet
// accesseur, la règle "charset, sinon http-equiv+content" serait écrite deux
// fois, dans deux modules, et divergerait au premier correctif ». La règle
// vit dans `web/text`, une seule fois, et `note_encoding()` l'appelle.
// L'arête `web/html -> web/text` est AUTORISÉE (§4.2) et déjà empruntée.

}  // namespace

dom::NodeId TreeBuilder::current() const {
  return open_.empty() ? root_ : open_.back().id;
}

// LE POINT D'INSERTION RÉEL. Voir `kMaxProfondeur` (tree_builder.hpp) pour ce
// qu'il borne et ce qu'il ne borne pas.
//
// ⚠️ LA PILE, ELLE, N'EST PAS TRONQUÉE : `open_` continue de recevoir chaque
// élément ouvert, avec son NOM et sa VRAIE poignée. C'est ce qui garde les
// règles 3 et 4 (fermeture implicite, dépilement à travers) EXACTES au-delà
// du plafond -- tronquer la pile ferait correspondre un `</b>` excédentaire
// à un `<b>` ANTÉRIEUR et dépilerait à travers lui, ce qui déplacerait du
// contenu. Seule la FORME de l'arbre s'aplatit.
dom::NodeId TreeBuilder::point_d_insertion() const {
  if (open_.size() > kMaxProfondeur) return open_[kMaxProfondeur - 1].id;
  return current();
}

// RÈGLE 1 -- LES TROIS SYNTHÈSES, faites par le PREMIER jeton qui les exige
// et jamais d'avance : c'est ce qui laisse un <html lang="fr"> réel porter
// ses attributs au lieu d'atterrir sur un <html> déjà synthétisé.
dom::NodeId TreeBuilder::ensure_html(dom::SourceSpan sp) {
  if (html_.valid()) return html_;
  html_ = mut_.create_element("html", sp);
  (void)mut_.insert_before(root_, html_, dom::kNullNode);
  open_.push_back({html_, "html"});
  return html_;
}

dom::NodeId TreeBuilder::ensure_head(dom::SourceSpan sp) {
  ensure_html(sp);
  if (head_.valid()) {
    if (!body_open_ && (open_.empty() || open_.back().id != head_)) open_.push_back({head_, "head"});
    return head_;
  }
  head_ = mut_.create_element("head", sp);
  (void)mut_.insert_before(html_, head_, dom::kNullNode);
  open_.push_back({head_, "head"});
  return head_;
}

dom::NodeId TreeBuilder::ensure_body(dom::SourceSpan sp) {
  ensure_html(sp);
  // LE <head> EXISTE TOUJOURS, MÊME VIDE : Document::head() ne doit jamais
  // rendre une poignée nulle (§8.2), et title() balaie ses enfants.
  if (!head_.valid()) {
    head_ = mut_.create_element("head", sp);
    (void)mut_.insert_before(html_, head_, dom::kNullNode);
  }
  // On dépile tout ce qui est au-dessus de <html> : le <head> et ce qu'il
  // contenait sont clos par l'ouverture du corps.
  while (open_.size() > 1) open_.pop_back();
  if (body_.valid()) { open_.push_back({body_, "body"}); body_open_ = true; return body_; }
  body_ = mut_.create_element("body", sp);
  (void)mut_.insert_before(html_, body_, dom::kNullNode);
  open_.push_back({body_, "body"});
  body_open_ = true;
  return body_;
}

// RÈGLE 3 -- ET EXACTEMENT LES TROIS AUTO-FERMETURES DU §7.4.
// ⚠️ RIEN D'AUTRE NE FERME UN <p>. La norme fait fermer <p> par tout élément
// de bloc (<div>, <ul>, <h1>…) ; le §7.4 ne liste QUE ces trois règles, et
// l'écart est DÉCLARÉ : « <p>a<div>b</div> » imbrique le <div> DANS le <p>.
// Le mode lecture le rend quand même -- le <div> reste un bloc à part
// entière (§10.3) -- et l'algorithme d'adoption du J5a le corrige.
void TreeBuilder::close_open(std::string_view name) {
  for (size_t i = open_.size(); i > 0; --i) {
    const OpenElement& e = open_[i - 1];
    if (e.name == name) { open_.resize(i - 1); return; }
    if (is_scope_boundary(e.name)) return;
  }
}

// LA REVALIDATION DE LA PILE D'ÉLÉMENTS OUVERTS. Elle dépile les poignées
// MORTES jusqu'au premier nœud vivant, et s'arrête là.
//
// ⚠️ ELLE LIT `Mutation::alive()`, ET C'EST LA SEULE RAISON POUR LAQUELLE CE
// LECTEUR EXISTE : le constructeur d'arbre ne tient pas de `Document`.
//
// ⚠️ DÉPILER, JAMAIS TROUER -- ET LE MOTIF QUI ÉTAIT ÉCRIT ICI ÉTAIT FAUX.
// Il disait : « un nœud mort AU MILIEU de la pile ne peut pas arriver --
// retirer un élément détache tout son sous-arbre, donc tout ce qui est
// au-dessus de lui dans la pile est mort aussi. » AUCUN DES DEUX VERBES NE
// TUE UN SOUS-ARBRE : `remove()` détache et garde tout VIVANT (son propre
// contrat, mutation.hpp), et `destroy()` tue exactement un nœud en laissant
// ses enfants vivants et détachés (mutation.cpp). Détruire `<div>` pendant
// que `<span>` est au-dessus de lui dans `open_` laisse `span` VIVANT AU
// SOMMET : ce balayage s'arrête au premier tour et la pile conserve une
// poignée morte EN SON MILIEU. C'est d'ailleurs pour cela que le cas de la
// tâche 6 tue `span` et non `div`.
//
// CE QUE FAIT RÉELLEMENT CETTE FONCTION, et c'est tout ce qu'elle promet :
// elle dépile les poignées mortes DEPUIS LE SOMMET et s'arrête au premier
// vivant. Borné, exact pour le cas qu'elle traite, et INCOMPLET pour l'autre
// -- écart ASSUMÉ et déclaré ici plutôt que nié.
//
// ⚠️ CONSÉQUENCE AU J3 SI RIEN NE CHANGE : une fois `span` dépilé, les
// insertions visent un parent MORT, `insert_before()` les refuse, et le
// contenu DISPARAÎT EN SILENCE au lieu d'être mal placé. Transformer ce
// dépilement en filtre complet est une décision du J3 ; corriger cette prose
// ne l'était pas.
void TreeBuilder::revalidate_open_elements() {
  while (!open_.empty() && !mut_.alive(open_.back().id)) open_.pop_back();
}

// ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR, et parce que le
// second passage de balayage.py signale une API `_for_tests` que plus aucun
// test n'appelle. Sans lui, `revalidate_open_elements()` n'a AUCUNE propriété
// observable et son cas ne pourrait rien asserter.
size_t TreeBuilder::open_elements_for_tests() const { return open_.size(); }

const PendingScript& TreeBuilder::pending_script() const { return pending_; }

void TreeBuilder::close_open_heading() {
  for (size_t i = open_.size(); i > 0; --i) {
    const OpenElement& e = open_[i - 1];
    if (is_heading(e.name)) { open_.resize(i - 1); return; }
    if (is_scope_boundary(e.name)) return;
  }
}

TreeBuilder::Action TreeBuilder::switch_to(ContentMode m, std::string_view end_tag) {
  requested_ = m;
  requested_end_tag_ = end_tag;
  return Action::SwitchTokenizer;
}

void TreeBuilder::append_char(const CharacterToken& c) {
  const dom::SourceSpan sp{c.offset, c.end};
  const std::string bytes = encode_utf8(c.ch);
  // LE CAS CHAUD : mille CharacterToken font UN nœud Text, et span.end est
  // ÉTENDU -- c'est ce qui garde text_in_range() exact (§8.3).
  if (text_run_.valid()) { (void)mut_.append_data(text_run_, bytes, sp); return; }
  text_run_ = mut_.create_text(bytes, sp);
  (void)mut_.insert_before(point_d_insertion(), text_run_, dom::kNullNode);
}

void TreeBuilder::note_encoding(const StartTagToken& t) {
  if (discovered_) return;                        // LE PREMIER GAGNE
  // ⚠️ AU-DELÀ DU PRÉ-BALAYAGE SEULEMENT, ET C'EST LA MOITIÉ DU CONTRAT (§6).
  // Dans les kSniffBytes premiers octets, `text::decide()` a DÉJÀ lu ce <meta>
  // et le décodeur est déjà le bon ; le signaler ferait redémarrer le moteur
  // pour arriver au MÊME encodage -- une reconstruction complète de l'arbre,
  // pour rien, sur chaque page ordinaire, qui porte justement son <meta> en
  // tête. Le garde vient de la tâche 3 et il ne bouge pas.
  if (t.offset < text::kSniffBytes) return;
  // ⚠️ UNE SEULE ÉCRITURE DE LA RÈGLE « charset, sinon http-equiv+content »,
  // ET ELLE VIT DANS web/text. C'est pour CE second appelant que
  // `text::encoding_of_meta()` prend un accesseur en std::function : le
  // constructeur d'arbre tient des `html::Attribute`, et l'arête
  // `web/text -> web/html` est INTERDITE (§4.3). Réécrire la règle ici en
  // ferait la seconde copie, et les deux divergeraient au premier correctif.
  //
  // ⚠️ UNE ÉTIQUETTE INCONNUE NE CONSOMME PAS LE TOUR : `encoding_of_meta()`
  // rend nullopt, on ne pose rien, et le <meta> suivant garde sa chance. Sinon
  // un <meta charset="unicode"> en tête d'une page latin-1 masque le vrai
  // <meta> qui suit, et la page sort en mojibake sur CHAQUE accent.
  if (const std::optional<text::Encoding> e = text::encoding_of_meta(
          [&t](std::string_view nom) -> std::string_view {
            for (const Attribute& a : t.attrs) {
              if (a.name == nom) return a.value;
            }
            return {};
          })) {
    discovered_ = *e;
  }
}

TreeBuilder::Action TreeBuilder::accept(const Token& t) {
  // std::visit EXHAUSTIF : ajouter un type de jeton sans le traiter ici ne
  // compile pas. C'est le même garde que -Wswitch sur `Yield`, transposé.
  return std::visit([this](const auto& tok) { return this->on(tok); }, t);
}

TreeBuilder::Action TreeBuilder::on(const DoctypeToken& t) {
  text_run_ = dom::kNullNode;
  // Un DOCTYPE après le début du document est IGNORÉ, comme la norme.
  if (html_.valid()) return Action::Continue;
  // LE CINQUIÈME ARGUMENT EST LE SEUL SITE D'APPEL DE `force_quirks` DANS TOUT
  // LE DÉPÔT : c'est lui qui fait de Document::force_quirks() un accesseur et
  // non de la mémoire en écriture seule (§15.1 n° 11).
  const dom::NodeId d = mut_.create_doctype(t.has_name ? t.name : "",
                                            t.has_public_id ? t.public_id : "",
                                            t.has_system_id ? t.system_id : "",
                                            t.force_quirks,
                                            {t.offset, t.end});
  (void)mut_.insert_before(root_, d, dom::kNullNode);
  return Action::Continue;
}

TreeBuilder::Action TreeBuilder::on(const CommentToken& t) {
  text_run_ = dom::kNullNode;
  const dom::NodeId c = mut_.create_comment(t.data, {t.offset, t.end});
  (void)mut_.insert_before(point_d_insertion(), c, dom::kNullNode);
  return Action::Continue;
}

TreeBuilder::Action TreeBuilder::on(const CharacterToken& t) {
  // LE CONTENU D'UN <script> NE DEVIENT PAS UN NŒUD TEXT PEINT ; il est
  // accumulé pour PendingScript, et l'élément reste vide dans l'arbre. C'est
  // ce qui fait que le mode lecture n'a rien à filtrer -- il n'y a rien à
  // filtrer. AVANT le collage au dernier nœud Text : la garde du dessous ne
  // doit jamais voir passer un caractère de script.
  if (script_element_.valid() && !open_.empty() && open_.back().id == script_element_) {
    // `encode_utf8()` (common/utf8.hpp), le MÊME que celui d'append_char().
    script_text_ += encode_utf8(t.ch);
    return Action::Continue;
  }
  // « AU NIVEAU DE LA TÊTE » : rien d'ouvert au-delà de <html>/<head>. Un
  // <style> ou un <title> ouvert nous en sort, et ses caractères vont DANS
  // lui.
  const bool at_head_level =
      open_.empty() || open_.back().id == html_ || open_.back().id == head_;
  if (!body_open_ && at_head_level) {
    // LES BLANCS N'OUVRENT PAS <body>, et ils sont jetés : le mode lecture les
    // réduirait de toute façon (§10.3), et les garder ferait apparaître un
    // nœud Text vide en tête de chaque document indenté.
    if (is_html_space(t.ch)) return Action::Continue;
    ensure_body({t.offset, t.end});
  }
  append_char(t);
  return Action::Continue;
}

TreeBuilder::Action TreeBuilder::on(const StartTagToken& t) {
  text_run_ = dom::kNullNode;
  const dom::SourceSpan sp{t.offset, t.end};
  const std::string& n = t.name;

  // LES TROIS STRUCTURELS. Le PREMIER porte ses attributs ; les suivants sont
  // IGNORÉS -- pas fusionnés : le constructeur d'arbre n'a aucun lecteur
  // d'attributs (il n'a pas de Document), donc il ne peut pas savoir lesquels
  // sont déjà là, et set_attr() ÉCRASE (§8.3).
  if (n == "html") {
    const bool neuf = !html_.valid();
    ensure_html(sp);
    if (neuf) for (const Attribute& a : t.attrs) (void)mut_.set_attr(html_, a.name, a.value);
    return Action::Continue;
  }
  if (n == "head") {
    if (!body_open_ && !head_.valid()) {
      ensure_head(sp);
      for (const Attribute& a : t.attrs) (void)mut_.set_attr(head_, a.name, a.value);
    }
    return Action::Continue;
  }
  if (n == "body") {
    const bool neuf = !body_.valid();
    ensure_body(sp);
    if (neuf) for (const Attribute& a : t.attrs) (void)mut_.set_attr(body_, a.name, a.value);
    return Action::Continue;
  }

  if (n == "meta") note_encoding(t);

  // RÈGLE 1, seconde moitié : tant que <body> n'est pas ouvert, un élément de
  // <head> y va ; TOUT AUTRE ouvre <body>.
  if (!body_open_) {
    if (is_head_element(n)) ensure_head(sp);
    else ensure_body(sp);
  }

  // RÈGLE 3.
  if (n == "li") close_open("li");
  else if (n == "p") close_open("p");
  else if (is_heading(n)) close_open_heading();

  const dom::NodeId e = mut_.create_element(n, sp);
  (void)mut_.insert_before(point_d_insertion(), e, dom::kNullNode);
  for (const Attribute& a : t.attrs) (void)mut_.set_attr(e, a.name, a.value);

  // RÈGLE 2 : les quatorze vides n'ouvrent JAMAIS, et `self_closing` est
  // ignoré -- sur un vide parce qu'il est redondant, sur un non-vide parce
  // que la norme le traite comme une balise ouvrante ordinaire (<div/>
  // OUVRE).
  if (is_void(n)) return Action::Continue;

  open_.push_back({e, n});

  // LES CINQ MODES DE CONTENU, posés ICI et jamais devinés par le tokeniseur.
  // ⚠️ LE RETOUR À `Data` N'EST PAS FAIT ICI : c'est le tokeniseur qui le
  // fait en reconnaissant la balise fermante appropriée (état *RCDATA end
  // tag name* de la norme, tâche 5). Un switch_to(Data) ajouté ici serait
  // une SECONDE autorité sur le même état, et les deux divergeraient sur
  // <title>a<title>b.
  if (n == "title" || n == "textarea") return switch_to(ContentMode::Rcdata, n);
  if (n == "style" || n == "xmp") return switch_to(ContentMode::Rawtext, n);
  if (n == "script") {
    // `e` EST DÉJÀ INSÉRÉ DANS L'ARBRE (le code générique ci-dessus l'a créé,
    // inséré et poussé sur `open_`) : l'ordre compte, `pending_.element`
    // désignera un nœud RÉEL, sans quoi le J3 aurait un currentScript
    // détaché. `src` est LU DEPUIS `t.attrs`, PAS relu sur le DOM : la table
    // d'attributs du nœud (déjà posée ci-dessus par `set_attr`) n'a pas de
    // second lecteur ici, et le tenir à part garde `on(CharacterToken)`
    // ignorant de tout sauf `script_element_`.
    script_element_ = e;
    script_text_.clear();
    script_offset_ = t.offset;
    script_src_.clear();
    for (const Attribute& a : t.attrs) {
      if (a.name == "src") { script_src_ = a.value; break; }
    }
    return switch_to(ContentMode::ScriptData, n);
  }
  if (n == "plaintext") return switch_to(ContentMode::Plaintext, n);
  return Action::Continue;
}

TreeBuilder::Action TreeBuilder::on(const EndTagToken& t) {
  const std::string& n = t.name;

  if (n == "html") {
    text_run_ = dom::kNullNode;
    // LA FIN DÉCLARÉE DU DOCUMENT. Ce qui suit </html> est PERDU, et c'est
    // l'écart assumé du J2 : la norme le reprend dans le mode « after body ».
    // ⚠️ ET CE N'EST PAS SEULEMENT DU CONTENU : voir `parser.cpp`, branche
    // `if (!tb_stopped_)`, pour les TROIS conséquences que cette phrase-ci ne
    // dit pas -- dont un `<script>` qui, au J3, ne s'exécutera JAMAIS, en
    // silence, alors que la norme l'exécute.
    open_.clear();
    return Action::Stop;
  }
  if (n == "body") {
    text_run_ = dom::kNullNode;
    // On dépile JUSQU'À <body> EXCLU : le laisser dans la pile fait que le
    // contenu égaré après </body> atterrit dans le corps, jamais sous
    // <html>.
    while (open_.size() > 1 && open_.back().id != body_) open_.pop_back();
    return Action::Continue;
  }

  if (n == "script" && script_element_.valid()) {
    // LE TOKENISEUR EST DÉJÀ REVENU EN Data DE LUI-MÊME : la norme fait
    // « switch to the data state » en émettant la balise fermante appropriée
    // (état ScriptDataEndTagName sur `>`), donc RIEN à redemander ici. Le
    // redemander poserait un second SwitchTokenizer que pump() honorerait
    // APRÈS la suspension, à un moment où le mode n'a plus de sens.
    while (!open_.empty() && open_.back().id != script_element_) open_.pop_back();
    if (!open_.empty()) open_.pop_back();
    pending_ = PendingScript{script_element_, script_text_, script_src_, script_offset_};
    script_element_ = dom::kNullNode;
    return Action::RunScript;
  }

  size_t found = open_.size();
  for (size_t i = open_.size(); i > 0; --i) {
    if (open_[i - 1].name == n) { found = i - 1; break; }
  }
  if (found == open_.size()) {
    // RÈGLE 4, première moitié : JETÉE SANS BRUIT... à une exception près.
    // RÈGLE 3, dernière clause : </p> sans <p> ouvert CRÉE un <p> vide.
    //
    // ⚠️ `text_run_` N'EST PAS REMIS À `kNullNode` DANS LA BRANCHE
    // « JETÉE SANS BRUIT » -- CORRECTION FAITE ICI, ET MESURÉE. Le corps
    // donné par la tâche remettait `text_run_` à zéro EN TÊTE de la
    // fonction, INCONDITIONNELLEMENT ; une balise fermante sans ouvrante
    // correspondante (`</div>` dans `<p>a</div>b`) ne change POURTANT rien à
    // l'arbre. La couper quand même scinde « a » et « b » en DEUX nœuds Text
    // adjacents au lieu d'un seul : web_html_tree_end_tags_are_dropped_or_
    // pop_through, première assertion, attend "ab" et rendait "a", "b".
    if (n == "p") {
      // ICI, EN REVANCHE, LA COUPURE EST NÉCESSAIRE : le <p> vide inséré
      // juste en dessous prend la place de `current()` dans l'ORDRE
      // D'ARBRE, et laisser `text_run_` vivant ferait qu'un texte arrivant
      // ENSUITE s'ajouterait à un nœud déjà posé AVANT ce <p> -- un texte
      // plus tard dans le temps mais plus tôt dans le document.
      text_run_ = dom::kNullNode;
      if (!body_open_) ensure_body({t.offset, t.end});
      const dom::NodeId p = mut_.create_element("p", {t.offset, t.end});
      (void)mut_.insert_before(point_d_insertion(), p, dom::kNullNode);
    }
    return Action::Continue;
  }
  // RÈGLE 4, seconde moitié : on dépile jusqu'à lui INCLUS -- c'est ce qui
  // fait que <div><span>x</div> ferme AUSSI le <span>. `current()` change
  // forcément : `text_run_` se coupe.
  text_run_ = dom::kNullNode;
  open_.resize(found);
  return Action::Continue;
}

TreeBuilder::Action TreeBuilder::on(const EofToken& t) {
  text_run_ = dom::kNullNode;
  // RÈGLE 6 : tout est dépilé, AUCUN nœud n'est jeté. Et la règle 1 tient
  // jusqu'au bout : un document vide a quand même <html>, <head> et <body>,
  // sinon Document::body() serait nul et le mode lecture n'aurait pas de
  // point de départ.
  if (!body_open_) ensure_body({t.offset, t.end});
  open_.clear();
  return Action::Stop;
}

}  // namespace sshos::web::html
