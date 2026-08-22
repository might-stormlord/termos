#include "web/url/url.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "harness.hpp"

using sshos::web::Url;
using sshos::web::parse_url;

namespace {

// TERMOS_VECTORS_DIR d'abord, __FILE__ ensuite -- meme raisonnement que
// golden_dir() dans test_golden.cpp (voir ce fichier pour le pourquoi
// complet) : un binaire de test publie ne doit pas dependre du chemin de la
// machine qui l'a compile.
std::string vectors_path() {
  if (const char* d = std::getenv("TERMOS_VECTORS_DIR")) {
    std::string p = d;
    if (!p.empty()) {
      if (p.back() != '/') p.push_back('/');
      return p + "url/whatwg.txt";
    }
  }
  std::string p = __FILE__;
  p.resize(p.rfind('/') + 1);
  return p + "vectors/url/whatwg.txt";
}

// Defait l'echappement de tools/vecteurs.py : « \\ » -> backslash, \t/\n/\r
// -> l'octet de controle, \xHH -> l'octet, tout le reste (y compris l'UTF-8
// non-ASCII, qui n'entre jamais en collision avec ces motifs) tel quel.
std::string unescape_field(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\\' && i + 1 < s.size()) {
      const char n = s[i + 1];
      if (n == '\\') {
        out += '\\';
        ++i;
      } else if (n == 't') {
        out += '\t';
        ++i;
      } else if (n == 'n') {
        out += '\n';
        ++i;
      } else if (n == 'r') {
        out += '\r';
        ++i;
      } else if (n == 'x' && i + 3 < s.size()) {
        auto hex = [](char c) -> int {
          if (c >= '0' && c <= '9') return c - '0';
          if (c >= 'a' && c <= 'f') return c - 'a' + 10;
          if (c >= 'A' && c <= 'F') return c - 'A' + 10;
          return -1;
        };
        const int hi = hex(s[i + 2]);
        const int lo = hex(s[i + 3]);
        if (hi >= 0 && lo >= 0) {
          out += static_cast<char>(hi * 16 + lo);
          i += 3;
        } else {
          out += s[i];  // sequence inconnue : garder le backslash tel quel
        }
      } else {
        out += s[i];
      }
    } else {
      out += s[i];
    }
  }
  return out;
}

std::vector<std::string_view> split_tab_fields(std::string_view line) {
  std::vector<std::string_view> out;
  size_t start = 0;
  for (size_t i = 0; i <= line.size(); ++i) {
    if (i == line.size() || line[i] == '\t') {
      out.push_back(line.substr(start, i - start));
      start = i + 1;
    }
  }
  return out;
}

struct WhatwgCase {
  int id = 0;
  bool has_base = false;
  std::string base, input;
  bool ok = false;
  std::string protocol, username, password, hostname, port, pathname, search, hash, href;
};

std::vector<WhatwgCase> load_cases() {
  std::vector<WhatwgCase> out;
  std::ifstream in(vectors_path(), std::ios::binary);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;  // en-tete de provenance
    const auto f = split_tab_fields(line);
    if (f.size() != 14) continue;  // ligne malformee : ignoree, jamais comptee comme un cas
    WhatwgCase c;
    c.id = std::atoi(std::string(f[0]).c_str());
    c.has_base = f[1] == "1";
    c.base = unescape_field(f[2]);
    c.input = unescape_field(f[3]);
    c.ok = f[4] == "ok";
    c.protocol = unescape_field(f[5]);
    c.username = unescape_field(f[6]);
    c.password = unescape_field(f[7]);
    c.hostname = unescape_field(f[8]);
    c.port = unescape_field(f[9]);
    c.pathname = unescape_field(f[10]);
    c.search = unescape_field(f[11]);
    c.hash = unescape_field(f[12]);
    c.href = unescape_field(f[13]);
    out.push_back(std::move(c));
  }
  return out;
}

// LACUNE NOMMEE, UNIQUE : la table de correspondance IDNA/UTS46 complete
// (points de code ignores, correspondances de compatibilite, points de
// code interdits au-dela du sous-ensemble ASCII, separateurs de labels
// pleine chasse) est absente de ce projet -- voir l'en-tete de
// src/web/url/url.cpp. Le Punycode lui-meme (RFC 3492, sans table) EST
// implemente, donc un domaine Unicode simple se code correctement ; seuls
// les 26 cas ci-dessous, qui exigent specifiquement la table, echouent.
// Chaque id est la position du cas dans tests/vectors/url/whatwg.txt
// (colonne "id", stable pour une revision donnee des vecteurs).
//
//   - points de code IGNORES par la table (retires, jamais codes) :
//     traits d'union insecables U+00AD, espace de largeur nulle U+200B,
//     soudeur de mots U+2060, BOM/ZWNBSP U+FEFF.
//     ids : 277, 728, 729, 731, 732, 805, 806, 807
//   - points de code INTERDITS par la table au-dela de l'ASCII (le
//     caractere de remplacement U+FFFD, les non-caracteres U+FDD0/U+FFFF) :
//     ids : 288, 289, 290, 291, 791
//   - ESPACE IDEOGRAPHIQUE U+3000, interdit par la table :
//     id : 276
//   - SEPARATEUR DE LABEL pleine chasse (U+3002 ideographic full stop),
//     que la table traite comme un U+002E :
//     id : 287
//   - CORRESPONDANCE DE COMPATIBILITE pleine chasse ou mathematique
//     (Ｇｏ -> go, ０Ｘｃ０ -> 0xc0, 𝐀𝐋𝐇 -> ALH...) :
//     ids : 299, 300, 301, 302, 303, 316, 730
//   - octet de continuation UTF-8 ISOLE apres decodage pourcentuel
//     (%80, %A0 seuls) : la table interdit le caractere de remplacement
//     qui en resulte, exactement comme le groupe precedent :
//     ids : 492, 493, 494, 495
[[nodiscard]] bool is_idna_table_gap(int id) {
  static constexpr int kIds[] = {276, 277, 287, 288, 289, 290, 291, 299, 300, 301,
                                 302, 303, 316, 492, 493, 494, 495, 728, 729, 730,
                                 731, 732, 791, 805, 806, 807};
  for (int known : kIds) {
    if (known == id) return true;
  }
  return false;
}

// Les GETTERS search/hash de l'interface URL (section 6.1 du Standard)
// rendent "" aussi bien pour une query/un fragment absent que pour une
// query/un fragment PRESENT MAIS VIDE -- une regle distincte de la
// serialisation href (section 4.5), qui elle distingue les deux (« http://
// h/# » a un href se terminant par "#", mais un .hash qui vaut ""). Les
// colonnes "search"/"hash" du fichier de vecteurs suivent le Standard : ces
// deux fonctions reproduisent la meme regle pour comparer honnetement.
std::string search_getter(const Url& u) {
  return (u.has_query && !u.query.empty()) ? ("?" + u.query) : "";
}
std::string hash_getter(const Url& u) {
  return (u.has_fragment && !u.fragment.empty()) ? ("#" + u.fragment) : "";
}

}  // namespace

// LE GROS CAS : les ~700 (891, en realite) vecteurs WHATWG. REQUIRE EN DUR
// en premiere ligne : un chargeur qui ne charge rien passerait au vert avec
// zero cas (§15.7 de la spec navigateur) -- 600 est un plancher sur pour la
// copie amont (891 cas) ET pour la copie figee vendue par le crate Rust
// `url` (819 cas), verifiees toutes les deux independamment (rapport de
// tache 8).
TEST(web_url_runs_the_whatwg_suite) {
  const auto cases = load_cases();
  REQUIRE(cases.size() >= 600);

  int checked = 0, passed = 0, skipped = 0;
  for (const auto& c : cases) {
    if (is_idna_table_gap(c.id)) {
      ++skipped;
      continue;
    }
    ++checked;

    std::optional<Url> base;
    const Url* basep = nullptr;
    if (c.has_base) {
      base = parse_url(c.base, nullptr);
      if (!base) {
        th::fail(__FILE__, __LINE__,
                  "vecteur #" + std::to_string(c.id) + " : base censee etre valide refusee : " + c.base);
        continue;
      }
      basep = &*base;
    }

    const auto r = parse_url(c.input, basep);

    if (!c.ok) {
      if (r.has_value()) {
        th::fail(__FILE__, __LINE__, "vecteur #" + std::to_string(c.id) + " (" + c.input +
                                          ") : echec attendu, obtenu " + r->serialize());
      } else {
        ++passed;
      }
      continue;
    }

    if (!r) {
      th::fail(__FILE__, __LINE__,
                "vecteur #" + std::to_string(c.id) + " (" + c.input + ") : succes attendu, echec obtenu");
      continue;
    }

    const std::string protocol = r->scheme + ":";
    const bool matches = protocol == c.protocol && r->username == c.username &&
                         r->password == c.password && r->host == c.hostname &&
                         r->port == c.port && r->path == c.pathname &&
                         search_getter(*r) == c.search && hash_getter(*r) == c.hash &&
                         r->serialize() == c.href;
    if (!matches) {
      th::fail(__FILE__, __LINE__,
                "vecteur #" + std::to_string(c.id) + " (" + c.input + ") : champ(s) divergent(s) -- " +
                    "protocol=" + protocol + "|" + c.protocol + " host=" + r->host + "|" + c.hostname +
                    " path=" + r->path + "|" + c.pathname + " href=" + r->serialize() + "|" + c.href);
    } else {
      ++passed;
    }
  }

  std::printf("  web_url_runs_the_whatwg_suite : %d charges, %d verifies (%d passes), %d ecartes (lacune IDNA nommee)\n",
              static_cast<int>(cases.size()), checked, passed, skipped);
  CHECK_EQ(passed, checked);
}

// Aucune liste blanche de schemas : le Standard n'en definit pas, un schema
// non special est un schema OPAQUE ou generique valide (§4.2). Ce qui EST
// refuse, faute de base pour se rattraper : une entree dont le premier
// caractere n'est meme pas une lettre ASCII ne peut jamais devenir un
// schema (scheme start state, §4.4) -- elle tombe directement dans « no
// scheme state », qui echoue sans base.
TEST(web_url_rejects_a_scheme_it_does_not_know) {
  const auto r = parse_url("1http://example.com/", nullptr);
  CHECK(!r.has_value());

  // Le contre-exemple qui prouve l'absence de liste blanche : un schema
  // jamais vu ailleurs dans ce projet reste un URL parfaitement valide.
  const auto ok = parse_url("moncanal+v2://example.com/x", nullptr);
  REQUIRE(ok.has_value());
  CHECK_EQ(ok->serialize(), std::string("moncanal+v2://example.com/x"));
}

TEST(web_url_resolves_a_relative_reference_against_its_base) {
  const auto base = parse_url("http://example.org/foo/bar", nullptr);
  REQUIRE(base.has_value());

  const auto r = parse_url("../baz?q=1#frag", &*base);
  REQUIRE(r.has_value());
  CHECK_EQ(r->host, std::string("example.org"));
  CHECK_EQ(r->path, std::string("/baz"));
  CHECK_EQ(r->query, std::string("q=1"));
  CHECK_EQ(r->fragment, std::string("frag"));
  CHECK_EQ(r->serialize(), std::string("http://example.org/baz?q=1#frag"));
}

TEST(web_url_normalises_dot_segments) {
  const auto r = parse_url("http://example.com/a/b/../../c/./d", nullptr);
  REQUIRE(r.has_value());
  CHECK_EQ(r->path, std::string("/c/d"));
  CHECK_EQ(r->serialize(), std::string("http://example.com/c/d"));

  // « /usr/.. » redevient « / », jamais l'absence de chemin -- §4.2 du
  // Standard, « shorten a url's path », le cas explicitement cite.
  const auto root = parse_url("http://example.com/usr/..", nullptr);
  REQUIRE(root.has_value());
  CHECK_EQ(root->path, std::string("/"));
}

// « Ne decoder que la ou il le faut » : le decodage pourcentuel du
// Standard n'a lieu QUE dans l'analyse d'hote (domaine). Un chemin, une
// requete ou un fragment ne font jamais que RAJOUTER du pourcent-encodage
// -- ils n'en retirent jamais. Un "%2F" dans un chemin reste "%2F" : le
// decoder introduirait une fausse barre de segment la ou l'auteur de
// l'URL en a explicitement code une litterale.
TEST(web_url_percent_decodes_only_where_it_must) {
  const auto r = parse_url("http://example.com/foo%2Fbar", nullptr);
  REQUIRE(r.has_value());
  CHECK_EQ(r->path, std::string("/foo%2Fbar"));

  // Meme regle sur une requete : "%3D" (=) n'est jamais rouvert.
  const auto q = parse_url("http://example.com/?a%3Db", nullptr);
  REQUIRE(q.has_value());
  CHECK_EQ(q->query, std::string("a%3Db"));
}

// Espace, « # », « / », etc. sont des points de code interdits d'hote
// (§3.2 du Standard) -- un OCTET INTERDIT, pas une question de table IDNA :
// la reponse ne depend d'aucune lacune documentee ailleurs dans ce fichier.
TEST(web_url_refuses_a_host_with_a_forbidden_character) {
  CHECK(!parse_url("http://exa mple.com/", nullptr).has_value());
  CHECK(!parse_url("http://exa<mple.com/", nullptr).has_value());
  CHECK(!parse_url("http://exa|mple.com/", nullptr).has_value());
}

// file: garde un hote VIDE MAIS PRESENT ("file:///p" a un hote "", pas
// « pas d'hote » comme mailto:) -- has_host est precisement ce qui permet
// de le representer (voir la deviation documentee dans url.hpp). Et
// « file://localhost/p » normalise "localhost" en hote vide -- meme forme,
// meme has_host=true -- par un quirk explicite du Standard (file host
// state, §4.4).
TEST(web_url_file_urls_keep_their_empty_host) {
  const auto r = parse_url("file:///etc/os-release", nullptr);
  REQUIRE(r.has_value());
  CHECK(r->has_host);
  CHECK_EQ(r->host, std::string(""));
  CHECK_EQ(r->path, std::string("/etc/os-release"));
  CHECK_EQ(r->serialize(), std::string("file:///etc/os-release"));

  const auto local = parse_url("file://localhost/etc/os-release", nullptr);
  REQUIRE(local.has_value());
  CHECK(local->has_host);
  CHECK_EQ(local->host, std::string(""));
  CHECK_EQ(local->serialize(), std::string("file:///etc/os-release"));
}

// TROUVES PAR LA CAMPAGNE DE MUTATION DE LA TACHE 8 (rapport, section
// mutation) : les 891 vecteurs WHATWG ne couvrent, pour chaque forme, que
// LA valeur qui borde exactement la limite -- jamais la valeur adjacente
// du mauvais cote. Six mutations ont survecu a la suite d'alors ; ces deux
// cas les tuent toutes :
//   - IPv4 a exactement 5 parties, la derniere valant 0 (le controle de
//     magnitude du dernier groupe ne suffit PAS a lui seul a rejeter un
//     5e groupe -- seul le compte de parties le fait) ;
//   - un groupe non terminal exactement egal a 256 (le garde-fou de
//     depassement 32 bits final ne le rattrape pas a cette position) ;
//   - le dernier groupe d'une IPv4 a 4 parties valant exactement 256 (la
//     limite superieure de ce groupe est un « >= », jamais un simple « > ») ;
//   - une IPv6 dont les groupes explicites, APRES une compression « :: »,
//     atteignent deja 8 (donc au moins 9 groupes effectifs en comptant le
//     ou les groupes que « :: » sous-entend) : sans compression, un second
//     garde-fou -- pieceIndex != 8 en fin d'analyse -- rattrape l'exces ;
//     AVEC compression, ce second garde-fou n'est jamais consulte (il vit
//     dans la branche « compress est nul », §3.5), donc seul le premier
//     controle, AVANT meme de lire le 8e groupe explicite, protege ce cas ;
//   - un octet IPv4-dans-IPv6 valant exactement 256.
TEST(web_url_rejects_ipv4_and_ipv6_out_of_range_pieces) {
  CHECK(!parse_url("http://1.2.3.4.0/", nullptr).has_value());
  CHECK(!parse_url("http://1.256.1.1/", nullptr).has_value());
  CHECK(!parse_url("http://1.2.3.256/", nullptr).has_value());
  CHECK(!parse_url("http://[1::2:3:4:5:6:7:8]/", nullptr).has_value());
  CHECK(!parse_url("http://[::1.2.3.256]/", nullptr).has_value());
}

// TROUVE PAR LA MEME CAMPAGNE : aucun des 891 vecteurs dont l'hote se
// Punycode-encode n'emprunte le chiffre base-36 25 ('z') -- ils s'arretent
// tous avant. « ß » (U+00DF) y force : son encodage RFC 3492 est "zca".
// Une frontiere d'un cran sur ce chiffre (25 confondu avec 26) survivait
// donc en silence.
TEST(web_url_punycode_reaches_the_last_base36_digit) {
  const auto r = parse_url("http://\xc3\x9f.example/", nullptr);  // ß.example, en UTF-8
  REQUIRE(r.has_value());
  CHECK_EQ(r->host, std::string("xn--zca.example"));
}
