// src/web/js/lexer.cpp -- le lexeur de web/js. Indépendant du tas : il lit une
// std::u16string_view et rend des Token par valeur.
#include "web/js/lexer.hpp"

#include <cstdlib>
#include <string>

namespace sshos::web::js {

namespace {

struct KwEntree { const char16_t* nom; Kw kw; };
// Tableau C à taille déduite : aucun constructeur global (§6.3).
inline constexpr KwEntree kMotsCles[] = {
    {u"break", Kw::Break},       {u"case", Kw::Case},         {u"catch", Kw::Catch},
    {u"continue", Kw::Continue}, {u"debugger", Kw::Debugger}, {u"default", Kw::Default},
    {u"delete", Kw::Delete},     {u"do", Kw::Do},             {u"else", Kw::Else},
    {u"finally", Kw::Finally},   {u"for", Kw::For},           {u"function", Kw::Function},
    {u"if", Kw::If},             {u"in", Kw::In},             {u"instanceof", Kw::Instanceof},
    {u"new", Kw::New},           {u"return", Kw::Return},     {u"switch", Kw::Switch},
    {u"this", Kw::This},         {u"throw", Kw::Throw},       {u"try", Kw::Try},
    {u"typeof", Kw::Typeof},     {u"var", Kw::Var},           {u"void", Kw::Void},
    {u"while", Kw::While},       {u"with", Kw::With},         {u"null", Kw::Null},
    {u"true", Kw::True},         {u"false", Kw::False},       {u"const", Kw::Const},
    {u"class", Kw::Class},       {u"enum", Kw::Enum},         {u"extends", Kw::Extends},
    {u"super", Kw::Super},       {u"export", Kw::Export},     {u"import", Kw::Import},
};

struct PunctEntree { const char16_t* texte; Punct p; };
// Du plus long au plus court : la première qui correspond est la plus longue.
inline constexpr PunctEntree kPuncts[] = {
    {u">>>=", Punct::UshrAssign},
    {u"===", Punct::StrictEq}, {u"!==", Punct::StrictNe}, {u">>>", Punct::Ushr},
    {u"<<=", Punct::ShlAssign}, {u">>=", Punct::ShrAssign}, {u"...", Punct::Ellipsis},
    {u"==", Punct::Eq}, {u"!=", Punct::Ne}, {u"<=", Punct::Le}, {u">=", Punct::Ge},
    {u"++", Punct::PlusPlus}, {u"--", Punct::MinusMinus}, {u"<<", Punct::Shl},
    {u">>", Punct::Shr}, {u"&&", Punct::AmpAmp}, {u"||", Punct::PipePipe},
    {u"+=", Punct::PlusAssign}, {u"-=", Punct::MinusAssign}, {u"*=", Punct::StarAssign},
    {u"%=", Punct::PercentAssign}, {u"&=", Punct::AmpAssign}, {u"|=", Punct::PipeAssign},
    {u"^=", Punct::CaretAssign}, {u"/=", Punct::SlashAssign}, {u"=>", Punct::Arrow},
    {u"{", Punct::LBrace}, {u"}", Punct::RBrace}, {u"(", Punct::LParen},
    {u")", Punct::RParen}, {u"[", Punct::LBracket}, {u"]", Punct::RBracket},
    {u".", Punct::Dot}, {u";", Punct::Semi}, {u",", Punct::Comma}, {u"<", Punct::Lt},
    {u">", Punct::Gt}, {u"+", Punct::Plus}, {u"-", Punct::Minus}, {u"*", Punct::Star},
    {u"%", Punct::Percent}, {u"&", Punct::Amp}, {u"|", Punct::Pipe}, {u"^", Punct::Caret},
    {u"!", Punct::Bang}, {u"~", Punct::Tilde}, {u"?", Punct::Question},
    {u":", Punct::Colon}, {u"=", Punct::Assign}, {u"/", Punct::Slash},
};

bool est_chiffre(int c) { return c >= '0' && c <= '9'; }
int val_hex(int c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}
// Début d'identifiant. LARGESSE DÉLIBÉRÉE : toute unité >= U+0080 qui n'est ni
// un blanc ni une fin de ligne est acceptée (la norme exige les catégories
// Unicode ID_Start/ID_Continue). Plus permissif que la norme, jamais plus
// strict : aucun programme valide n'est rejeté ni ne change de sens.
bool debut_ident(int c) {
  if (c < 0) return false;
  if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '$' || c == '_') return true;
  return c >= 0x80 && !is_js_whitespace(static_cast<char16_t>(c)) &&
         !is_line_terminator(static_cast<char16_t>(c));
}
bool partie_ident(int c) { return debut_ident(c) || est_chiffre(c); }

}  // namespace

bool is_line_terminator(char16_t c) {
  return c == 0x0A || c == 0x0D || c == 0x2028 || c == 0x2029;
}

bool is_js_whitespace(char16_t c) {
  switch (c) {
    case 0x09: case 0x0B: case 0x0C: case 0x20: case 0xA0: case 0xFEFF:
    case 0x1680: case 0x202F: case 0x205F: case 0x3000:
      return true;
    default:
      return c >= 0x2000 && c <= 0x200A;
  }
}

Lexer::Lexer(std::u16string_view source) : src_(source) {}

int Lexer::ch(size_t k) const {
  return pos_ + k < src_.size() ? static_cast<int>(src_[pos_ + k]) : -1;
}

void Lexer::avancer() {
  if (pos_ >= src_.size()) return;
  const char16_t c = src_[pos_++];
  if (c == 0x0D) {
    if (pos_ < src_.size() && src_[pos_] == 0x0A) ++pos_;   // CR LF : une seule fin de ligne
    ++line_; col_ = 1;
  } else if (is_line_terminator(c)) {
    ++line_; col_ = 1;
  } else {
    ++col_;
  }
}

void Lexer::rembobiner(uint32_t pos, uint32_t line, uint32_t col) {
  pos_ = pos > src_.size() ? static_cast<uint32_t>(src_.size()) : pos;
  line_ = line;
  col_ = col;
  // `-->` n'est un commentaire qu'en tête de ligne : on le redécouvre en
  // remontant sur les blancs jusqu'à une fin de ligne ou au début.
  size_t i = pos_;
  debut_de_ligne_ = true;
  while (i > 0) {
    const char16_t c = src_[i - 1];
    if (is_line_terminator(c)) break;
    if (!is_js_whitespace(c)) { debut_de_ligne_ = false; break; }
    --i;
  }
}

void Lexer::echouer(Token& t, const char16_t* msg) {
  t.tok = Tok::Error;
  t.text = msg;
  t.end = pos_;
}

// Saute blancs et commentaires ; pose newline_before. Faux : commentaire
// /* non terminé (t porte déjà l'erreur).
bool Lexer::sauter_blancs(Token& t) {
  while (pos_ < src_.size()) {
    const int c = ch();
    if (is_line_terminator(static_cast<char16_t>(c))) {
      t.newline_before = true;
      debut_de_ligne_ = true;
      avancer();
    } else if (is_js_whitespace(static_cast<char16_t>(c))) {
      avancer();
    } else if (c == '/' && ch(1) == '/') {
      while (pos_ < src_.size() && !is_line_terminator(src_[pos_])) avancer();
    } else if (c == '/' && ch(1) == '*') {
      t.start = pos_; t.line = line_; t.col = col_;
      avancer(); avancer();
      bool ferme = false;
      while (pos_ < src_.size()) {
        if (ch() == '*' && ch(1) == '/') { avancer(); avancer(); ferme = true; break; }
        if (is_line_terminator(src_[pos_])) { t.newline_before = true; debut_de_ligne_ = true; }
        avancer();
      }
      if (!ferme) { echouer(t, u"commentaire non terminé"); return false; }
    } else if (c == '<' && ch(1) == '!' && ch(2) == '-' && ch(3) == '-') {
      // Commentaire HTML d'ouverture : web réel, pas ES5.1 (Annexe B d'ES2015).
      while (pos_ < src_.size() && !is_line_terminator(src_[pos_])) avancer();
    } else if (c == '-' && ch(1) == '-' && ch(2) == '>' && debut_de_ligne_) {
      while (pos_ < src_.size() && !is_line_terminator(src_[pos_])) avancer();
    } else {
      break;
    }
  }
  return true;
}

Token Lexer::jeton_suivant(Goal goal, Interrupt& in) {
  Token t;
  in.poll();   // UN POLL PAR JETON (§15.1, boucle n° 2)
  if (in.stopped()) {
    t.tok = Tok::Interrupted;
    t.start = t.end = pos_; t.line = line_; t.col = col_;
    return t;
  }
  if (!sauter_blancs(t)) { return t; }
  t.start = pos_; t.line = line_; t.col = col_;
  if (pos_ >= src_.size()) { t.tok = Tok::Eof; t.end = pos_; return t; }
  debut_de_ligne_ = false;
  const int c = ch();
  if (est_chiffre(c) || (c == '.' && est_chiffre(ch(1)))) {
    lire_nombre(t);
  } else if (c == '"' || c == '\'') {
    lire_chaine(t, static_cast<char16_t>(c));
  } else if (c == '`') {
    avancer();
    lire_gabarit(t);
  } else if (debut_ident(c) || c == '\\') {
    lire_identifiant(t);
  } else if (c == '/' && goal == Goal::RegExp) {
    lire_regex(t);
  } else {
    for (const PunctEntree& e : kPuncts) {
      size_t n = 0;
      while (e.texte[n]) ++n;
      bool ok = true;
      for (size_t i = 0; i < n; ++i)
        if (ch(i) != static_cast<int>(e.texte[i])) { ok = false; break; }
      if (!ok) continue;
      for (size_t i = 0; i < n; ++i) avancer();
      t.tok = Tok::Punct;
      t.punct = e.p;
      t.end = pos_;
      return t;
    }
    avancer();
    echouer(t, u"caractère inattendu");
  }
  return t;
}

Token Lexer::suite_de_gabarit(Interrupt& in) {
  Token t;
  in.poll();
  if (in.stopped()) {
    t.tok = Tok::Interrupted;
    t.start = t.end = pos_; t.line = line_; t.col = col_;
    return t;
  }
  t.start = pos_ > 0 ? pos_ - 1 : 0;   // le `}` déjà consommé
  t.line = line_; t.col = col_ > 1 ? col_ - 1 : 1;
  debut_de_ligne_ = false;
  lire_gabarit(t);
  return t;
}

void Lexer::lire_nombre(Token& t) {
  t.tok = Tok::Number;
  std::string ascii;
  const int c = ch();
  bool fait = false;
  if (c == '0' && (ch(1) == 'x' || ch(1) == 'X')) {
    avancer(); avancer();
    ascii = "0x";
    if (val_hex(ch()) < 0) { echouer(t, u"nombre hexadécimal sans chiffre"); return; }
    while (val_hex(ch()) >= 0) { ascii += static_cast<char>(ch()); avancer(); }
    fait = true;   // strtod lit l'hexadécimal avec un arrondi correct
  } else if (c == '0' && est_chiffre(ch(1))) {
    // Octal hérité (Annexe B.1.1) si tous les chiffres sont 0-7 ; sinon (08, 09)
    // décimal.
    size_t n = 1;
    bool octal = true;
    while (est_chiffre(ch(n))) { if (ch(n) > '7') octal = false; ++n; }
    if (octal) {
      double v = 0;
      for (size_t i = 0; i < n; ++i) { v = v * 8 + (ch(i) - '0'); }
      for (size_t i = 0; i < n; ++i) avancer();
      t.number = v;
      fait = true;
      ascii = "-";
    }
  }
  if (!fait) {
    while (est_chiffre(ch())) { ascii += static_cast<char>(ch()); avancer(); }
    if (ch() == '.') {
      ascii += '.'; avancer();
      while (est_chiffre(ch())) { ascii += static_cast<char>(ch()); avancer(); }
    }
    if (ch() == 'e' || ch() == 'E') {
      ascii += 'e'; avancer();
      if (ch() == '+' || ch() == '-') { ascii += static_cast<char>(ch()); avancer(); }
      if (!est_chiffre(ch())) { echouer(t, u"exposant sans chiffre"); return; }
      while (est_chiffre(ch())) { ascii += static_cast<char>(ch()); avancer(); }
    }
  }
  if (ascii != "-") {
    // strtod : la conversion décimale correctement arrondie de la glibc. Jamais
    // v = v*10 + d, qui perd la dernière décimale au-delà de 2^53.
    t.number = std::strtod(ascii.c_str(), nullptr);
  }
  if (partie_ident(ch()) || ch() == '\\') {
    echouer(t, u"identifiant collé à un nombre");
    return;
  }
  t.end = pos_;
}

bool Lexer::lire_echappement(std::u16string& out, bool, const char16_t*& msg) {
  const int c = ch();
  if (c < 0) { msg = u"chaîne non terminée"; return false; }
  switch (c) {
    case 'n': out += u'\n'; avancer(); return true;
    case 't': out += u'\t'; avancer(); return true;
    case 'r': out += u'\r'; avancer(); return true;
    case 'b': out += u'\b'; avancer(); return true;
    case 'f': out += u'\f'; avancer(); return true;
    case 'v': out += u'\v'; avancer(); return true;
    case 'x': case 'u': {
      const int n = c == 'x' ? 2 : 4;
      int v = 0;
      for (int i = 1; i <= n; ++i) {
        const int h = val_hex(ch(i));
        if (h < 0) { msg = u"échappement hexadécimal invalide"; return false; }
        v = v * 16 + h;
      }
      for (int i = 0; i <= n; ++i) avancer();
      out += static_cast<char16_t>(v);
      return true;
    }
    default: break;
  }
  if (c >= '0' && c <= '7') {
    // \0 (non suivi d'un chiffre) et octaux hérités \0-\377 (Annexe B.1.2).
    int v = 0, n = 0;
    const int max = c <= '3' ? 3 : 2;
    while (n < max && ch() >= '0' && ch() <= '7') { v = v * 8 + (ch() - '0'); avancer(); ++n; }
    out += static_cast<char16_t>(v);
    return true;
  }
  if (is_line_terminator(static_cast<char16_t>(c))) {
    avancer();   // continuation de ligne : rien n'est ajouté (CR LF compris)
    return true;
  }
  out += static_cast<char16_t>(c);   // tout autre \c vaut c
  avancer();
  return true;
}

void Lexer::lire_chaine(Token& t, char16_t quote) {
  t.tok = Tok::String;
  avancer();
  for (;;) {
    const int c = ch();
    if (c < 0 || c == 0x0A || c == 0x0D || c == 0x2028 || c == 0x2029) {
      echouer(t, u"chaîne non terminée");
      return;
    }
    if (c == quote) { avancer(); break; }
    if (c == '\\') {
      avancer();
      const char16_t* msg = nullptr;
      if (!lire_echappement(t.text, false, msg)) { echouer(t, msg); return; }
      continue;
    }
    t.text += static_cast<char16_t>(c);
    avancer();
  }
  t.end = pos_;
}

void Lexer::lire_gabarit(Token& t) {
  // Appelé après l'ouverture (` ou }). Une fin de ligne est permise ; CR et
  // CR LF sont normalisés en LF.
  for (;;) {
    const int c = ch();
    if (c < 0) { echouer(t, u"gabarit non terminé"); return; }
    if (c == '`') {
      avancer();
      t.tok = (src_[t.start] == u'`') ? Tok::NoSubstTemplate : Tok::TemplateTail;
      break;
    }
    if (c == '$' && ch(1) == '{') {
      avancer(); avancer();
      t.tok = (src_[t.start] == u'`') ? Tok::TemplateHead : Tok::TemplateMiddle;
      break;
    }
    if (c == '\\') {
      avancer();
      const char16_t* msg = nullptr;
      if (!lire_echappement(t.text, true, msg)) { echouer(t, msg); return; }
      continue;
    }
    if (c == 0x0D) { t.text += u'\n'; avancer(); continue; }
    t.text += static_cast<char16_t>(c);
    avancer();
  }
  t.end = pos_;
}

void Lexer::lire_identifiant(Token& t) {
  t.tok = Tok::Ident;
  bool echappe = false;
  for (;;) {
    const int c = ch();
    if (c == '\\') {
      if (ch(1) != 'u') { avancer(); echouer(t, u"échappement d'identifiant invalide"); return; }
      int v = 0;
      for (int i = 2; i <= 5; ++i) {
        const int h = val_hex(ch(i));
        if (h < 0) { avancer(); echouer(t, u"échappement d'identifiant invalide"); return; }
        v = v * 16 + h;
      }
      for (int i = 0; i < 6; ++i) avancer();
      t.text += static_cast<char16_t>(v);
      echappe = true;
    } else if (partie_ident(c)) {
      t.text += static_cast<char16_t>(c);
      avancer();
    } else {
      break;
    }
  }
  t.end = pos_;
  if (echappe) return;   // un nom écrit avec \u n'est jamais un mot-clé
  for (const KwEntree& e : kMotsCles) {
    if (std::u16string_view(e.nom) == t.text) {
      t.tok = Tok::Keyword;
      t.kw = e.kw;
      return;
    }
  }
}

void Lexer::lire_regex(Token& t) {
  // Le lexeur DÉLIMITE seulement ; il ne valide pas le motif (satellite RegExp).
  t.tok = Tok::Regex;
  avancer();
  bool classe = false;
  for (;;) {
    const int c = ch();
    if (c < 0 || is_line_terminator(static_cast<char16_t>(c))) {
      echouer(t, u"expression régulière non terminée");
      return;
    }
    if (c == '\\') {
      t.text += u'\\'; avancer();
      const int d = ch();
      if (d < 0 || is_line_terminator(static_cast<char16_t>(d))) {
        echouer(t, u"expression régulière non terminée");
        return;
      }
      t.text += static_cast<char16_t>(d); avancer();
      continue;
    }
    if (c == '[') classe = true;
    else if (c == ']') classe = false;
    else if (c == '/' && !classe) { avancer(); break; }
    t.text += static_cast<char16_t>(c);
    avancer();
  }
  while (partie_ident(ch())) { t.flags += static_cast<char16_t>(ch()); avancer(); }
  t.end = pos_;
}

}  // namespace sshos::web::js
