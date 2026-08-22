#include "web/url/url.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common/utf8.hpp"

// IMPLEMENTATION DU « URL Standard » (WHATWG, https://url.spec.whatwg.org/).
// Le texte normatif a ete lu directement (analyseur de base, section 4.4 ;
// analyse d'hote, section 3 ; serialisation, section 4.5) pour ecrire ce
// fichier -- comme le reste du projet implemente RFC 8448 ou FIPS-197 a
// partir du texte, jamais d'un port de code existant. Zero dependance.
//
// CE QUI EST DELIBEREMENT HORS PERIMETRE, ET POURQUOI (detaille dans le
// rapport de tache 8) : la table de correspondance IDNA/UTS46 complete
// (caracteres ignores, correspondances de compatibilite, points de code
// interdits au-dela du sous-ensemble ASCII, normalisation NFC, separateurs
// de labels pleine chasse). Cette table pese des dizaines de milliers
// d'entrees Unicode et n'a pas d'equivalent « donnee pure, zero dependance »
// dans ce projet. A la place : le PUNYCODE lui-meme (RFC 3492) EST
// implemente -- c'est un algorithme generique, sans table -- si bien qu'un
// domaine Unicode simple (accents, CJK, emoji) se code correctement, et
// seuls les cas qui exigent la table (caracteres ignores, correspondances
// de compatibilite plein-chasse, points de code interdits par la table)
// restent une lacune nommee, comptee, dans tests/test_web_url.cpp.

namespace sshos::web {
namespace {

// ---------------------------------------------------------------- generalites

[[nodiscard]] bool ascii_alpha(int c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
[[nodiscard]] bool ascii_digit(int c) { return c >= '0' && c <= '9'; }
[[nodiscard]] bool ascii_alnum(int c) { return ascii_alpha(c) || ascii_digit(c); }
[[nodiscard]] bool ascii_hex_digit(int c) {
  return ascii_digit(c) || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}
[[nodiscard]] int ascii_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
[[nodiscard]] int hex_value(int c) {
  if (ascii_digit(c)) return c - '0';
  return ascii_lower(c) - 'a' + 10;
}
[[nodiscard]] char hex_digit_upper(int v) {
  return v < 10 ? static_cast<char>('0' + v) : static_cast<char>('A' + v - 10);
}

[[nodiscard]] bool ci_equals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (ascii_lower(static_cast<unsigned char>(a[i])) !=
        ascii_lower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

// ------------------------------------------------------------- schemas speciaux

[[nodiscard]] bool is_special_scheme(std::string_view s) {
  return s == "ftp" || s == "file" || s == "http" || s == "https" || s == "ws" ||
         s == "wss";
}

// -1 = pas de port par defaut (schema generique, ou "file").
[[nodiscard]] int default_port_for(std::string_view s) {
  if (s == "ftp") return 21;
  if (s == "http" || s == "ws") return 80;
  if (s == "https" || s == "wss") return 443;
  return -1;
}

// ------------------------------------------------------------- pourcent-encodage
//
// Les ensembles du Standard sont definis sur des POINTS DE CODE, mais tout
// octet >= 0x7F (C0 control percent-encode set) est TOUJOURS echappe dans
// TOUS les ensembles -- et un octet >= 0x80 n'est jamais qu'une continuation
// ou un octet de tete UTF-8, jamais un delimiteur ASCII. Consequence : coder
// point-de-code-par-point-de-code ou octet-par-octet donne EXACTEMENT le
// meme resultat pour une entree UTF-8 bien formee. Ce fichier code donc
// directement sur les octets, sans jamais decoder l'UTF-8 pour cette
// operation -- seul le decoupage en labels de domaine (plus bas) en a
// besoin.

[[nodiscard]] bool in_c0_set(unsigned char b) { return b <= 0x1F || b >= 0x7F; }
[[nodiscard]] bool in_fragment_set(unsigned char b) {
  return in_c0_set(b) || b == ' ' || b == '"' || b == '<' || b == '>' || b == '`';
}
[[nodiscard]] bool in_query_set(unsigned char b) {
  return in_c0_set(b) || b == ' ' || b == '"' || b == '#' || b == '<' || b == '>';
}
[[nodiscard]] bool in_special_query_set(unsigned char b) {
  return in_query_set(b) || b == '\'';
}
[[nodiscard]] bool in_path_set(unsigned char b) {
  return in_query_set(b) || b == '?' || b == '^' || b == '`' || b == '{' || b == '}';
}
[[nodiscard]] bool in_userinfo_set(unsigned char b) {
  return in_path_set(b) || b == '/' || b == ':' || b == ';' || b == '=' || b == '@' ||
         (b >= '[' && b <= ']') || b == '|';
}

template <class Pred>
std::string percent_encode(std::string_view in, Pred in_set) {
  std::string out;
  out.reserve(in.size());
  for (unsigned char b : in) {
    if (in_set(b)) {
      out += '%';
      out += hex_digit_upper((b >> 4) & 0xF);
      out += hex_digit_upper(b & 0xF);
    } else {
      out += static_cast<char>(b);
    }
  }
  return out;
}

// Decodage indulgent : un « % » non suivi de deux chiffres hexadecimaux
// passe tel quel, ce que le Standard appelle une erreur de validation NON
// fatale -- jamais un echec.
std::string percent_decode(std::string_view in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    unsigned char b = static_cast<unsigned char>(in[i]);
    if (b == '%' && i + 2 < in.size() && ascii_hex_digit(static_cast<unsigned char>(in[i + 1])) &&
        ascii_hex_digit(static_cast<unsigned char>(in[i + 2]))) {
      out += static_cast<char>(hex_value(static_cast<unsigned char>(in[i + 1])) * 16 +
                                hex_value(static_cast<unsigned char>(in[i + 2])));
      i += 2;
    } else {
      out += static_cast<char>(b);
    }
  }
  return out;
}

// ------------------------------------------------------------- decoupage strict

// « strictement decoupe » du Standard : un delimiteur en tete, en queue, ou
// consecutif produit des morceaux vides -- jamais de fusion.
[[nodiscard]] std::vector<std::string_view> strict_split(std::string_view s, char delim) {
  std::vector<std::string_view> parts;
  size_t start = 0;
  for (size_t i = 0; i <= s.size(); ++i) {
    if (i == s.size() || s[i] == delim) {
      parts.push_back(s.substr(start, i - start));
      start = i + 1;
    }
  }
  return parts;
}

// --------------------------------------------------------------------- hotes
//
// Points de code interdits (section 3.2 du Standard).

[[nodiscard]] bool is_forbidden_host_code_point(unsigned char c) {
  switch (c) {
    case 0x00:
    case '\t':
    case '\n':
    case '\r':
    case ' ':
    case '#':
    case '/':
    case ':':
    case '<':
    case '>':
    case '?':
    case '@':
    case '[':
    case '\\':
    case ']':
    case '^':
    case '|':
      return true;
    default:
      return false;
  }
}
[[nodiscard]] bool is_forbidden_domain_code_point(unsigned char c) {
  return is_forbidden_host_code_point(c) || c <= 0x1F || c == '%' || c == 0x7F;
}

// ---------------------------------------------------------------------- IPv4

// Rend nullopt sur echec. L'indicateur « erreur de validation » du Standard
// (partie hexadecimale/octale, zero en tete) n'affecte jamais l'issue -- il
// n'est donc pas transporte ici.
[[nodiscard]] std::optional<uint64_t> parse_ipv4_number(std::string_view part) {
  if (part.empty()) return std::nullopt;
  int radix = 10;
  size_t i = 0;
  if (part.size() >= 2 && part[0] == '0' && (part[1] == 'x' || part[1] == 'X')) {
    radix = 16;
    i = 2;
  } else if (part.size() >= 2 && part[0] == '0') {
    radix = 8;
    i = 1;
  }
  std::string_view digits = part.substr(i);
  if (digits.empty()) return 0ULL;  // « (0, true) » du Standard -- l'indicateur ne compte pas
  uint64_t out = 0;
  for (char ch : digits) {
    unsigned char uch = static_cast<unsigned char>(ch);
    int d;
    if (ascii_digit(uch)) {
      d = uch - '0';
    } else if (radix == 16 && ascii_hex_digit(uch)) {
      d = hex_value(uch);
    } else {
      return std::nullopt;
    }
    if (d >= radix) return std::nullopt;
    // Saturer plutot que deborder : au-dela, la partie echouera de toute
    // facon aux controles ">255" / ">=256^(5-n)" de l'appelant.
    if (out > (UINT64_MAX - static_cast<uint64_t>(d)) / static_cast<uint64_t>(radix)) {
      out = UINT64_MAX;
    } else {
      out = out * static_cast<uint64_t>(radix) + static_cast<uint64_t>(d);
    }
  }
  return out;
}

[[nodiscard]] uint64_t pow256(int k) {
  uint64_t r = 1;
  for (int i = 0; i < k; ++i) r *= 256;
  return r;
}

// « http://1.2.3/ » est une IPv4 legale (notation BSD abregee : A.B.C veut
// dire A.B.0.C) -- une partie manquante est une erreur de validation NON
// fatale du Standard, jamais un echec. Seul un EXCES de parties (>4) echoue.
[[nodiscard]] std::optional<uint32_t> parse_ipv4(std::string_view input) {
  auto parts = strict_split(input, '.');
  if (!parts.empty() && parts.back().empty() && parts.size() > 1) parts.pop_back();
  if (parts.size() > 4) return std::nullopt;

  std::vector<uint64_t> numbers;
  numbers.reserve(parts.size());
  for (auto part : parts) {
    auto n = parse_ipv4_number(part);
    if (!n) return std::nullopt;
    numbers.push_back(*n);
  }
  for (size_t i = 0; i + 1 < numbers.size(); ++i) {
    if (numbers[i] > 255) return std::nullopt;
  }
  if (numbers.empty()) return std::nullopt;  // garde : l'appelant ne passe jamais ""
  if (numbers.back() >= pow256(5 - static_cast<int>(numbers.size()))) return std::nullopt;

  uint64_t ipv4 = numbers.back();
  numbers.pop_back();
  int counter = 0;
  for (uint64_t n : numbers) {
    ipv4 += n * pow256(3 - counter);
    ++counter;
  }
  if (ipv4 > 0xFFFFFFFFULL) return std::nullopt;  // defensif : deja exclu par les controles ci-dessus
  return static_cast<uint32_t>(ipv4);
}

[[nodiscard]] std::string serialize_ipv4(uint32_t address) {
  std::string out;
  uint32_t n = address;
  for (int i = 1; i <= 4; ++i) {
    out = std::to_string(n % 256) + out;
    if (i != 4) out = "." + out;
    n /= 256;
  }
  return out;
}

// ---------------------------------------------------------------------- IPv6

using Ipv6Address = std::array<uint16_t, 8>;

// Port direct de « The IPv6 parser » (section 3.5 du Standard) : pointeur et
// « c » deviennent pos/cur() ci-dessous, sur le sous-texte deja debarrasse
// de ses crochets.
[[nodiscard]] std::optional<Ipv6Address> parse_ipv6(std::string_view input) {
  Ipv6Address address{};
  int piece_index = 0;
  std::optional<int> compress;

  long pos = 0;
  const long len = static_cast<long>(input.size());
  auto cur = [&]() -> int {
    if (pos < 0 || pos >= len) return -1;
    return static_cast<unsigned char>(input[static_cast<size_t>(pos)]);
  };
  auto remaining = [&]() -> std::string_view {
    long from = pos + 1;
    if (from >= len) return {};
    return input.substr(static_cast<size_t>(from));
  };

  if (cur() == ':') {
    if (remaining().empty() || remaining()[0] != ':') return std::nullopt;
    pos += 2;
    ++piece_index;
    compress = piece_index;
  }

  while (cur() != -1) {
    if (piece_index == 8) return std::nullopt;
    if (cur() == ':') {
      if (compress.has_value()) return std::nullopt;
      ++pos;
      ++piece_index;
      compress = piece_index;
      continue;
    }

    int value = 0, length = 0;
    while (length < 4 && ascii_hex_digit(cur())) {
      value = value * 0x10 + hex_value(cur());
      ++pos;
      ++length;
    }

    if (cur() == '.') {
      if (length == 0) return std::nullopt;
      pos -= length;
      if (piece_index > 6) return std::nullopt;
      int numbers_seen = 0;
      while (cur() != -1) {
        std::optional<int> ipv4_piece;
        if (numbers_seen > 0) {
          if (cur() == '.' && numbers_seen < 4) {
            ++pos;
          } else {
            return std::nullopt;
          }
        }
        if (!ascii_digit(cur())) return std::nullopt;
        while (ascii_digit(cur())) {
          int number = cur() - '0';
          if (!ipv4_piece) {
            ipv4_piece = number;
          } else if (*ipv4_piece == 0) {
            return std::nullopt;
          } else {
            ipv4_piece = *ipv4_piece * 10 + number;
          }
          if (*ipv4_piece > 255) return std::nullopt;
          ++pos;
        }
        address[static_cast<size_t>(piece_index)] = static_cast<uint16_t>(
            address[static_cast<size_t>(piece_index)] * 0x100 + *ipv4_piece);
        ++numbers_seen;
        if (numbers_seen == 2 || numbers_seen == 4) ++piece_index;
      }
      if (numbers_seen != 4) return std::nullopt;
      break;
    } else if (cur() == ':') {
      ++pos;
      if (cur() == -1) return std::nullopt;
    } else if (cur() != -1) {
      return std::nullopt;
    }
    address[static_cast<size_t>(piece_index)] = static_cast<uint16_t>(value);
    ++piece_index;
  }

  if (compress.has_value()) {
    int swaps = piece_index - *compress;
    piece_index = 7;
    while (piece_index != 0 && swaps > 0) {
      std::swap(address[static_cast<size_t>(piece_index)],
                address[static_cast<size_t>(*compress + swaps - 1)]);
      --piece_index;
      --swaps;
    }
  } else if (piece_index != 8) {
    return std::nullopt;
  }
  return address;
}

[[nodiscard]] std::optional<int> ipv6_compress_index(const Ipv6Address& a) {
  std::optional<int> longest_index, found_index;
  int longest_size = 1, found_size = 0;
  for (int i = 0; i < 8; ++i) {
    if (a[static_cast<size_t>(i)] != 0) {
      if (found_size > longest_size) {
        longest_index = found_index;
        longest_size = found_size;
      }
      found_index.reset();
      found_size = 0;
    } else {
      if (!found_index) found_index = i;
      ++found_size;
    }
  }
  if (found_size > longest_size) return found_index;
  return longest_index;
}

[[nodiscard]] std::string serialize_ipv6(const Ipv6Address& a) {
  std::string out;
  std::optional<int> compress = ipv6_compress_index(a);
  bool ignore0 = false;
  for (int i = 0; i < 8; ++i) {
    if (ignore0 && a[static_cast<size_t>(i)] == 0) continue;
    if (ignore0) ignore0 = false;
    if (compress && *compress == i) {
      out += (i == 0) ? "::" : ":";
      ignore0 = true;
      continue;
    }
    char buf[8];
    int n = std::snprintf(buf, sizeof buf, "%x", a[static_cast<size_t>(i)]);
    out.append(buf, static_cast<size_t>(n));
    if (i != 7) out += ':';
  }
  return out;
}

// ------------------------------------------------------------------ Punycode
//
// RFC 3492, tel quel : un algorithme generique de compression d'entiers,
// SANS AUCUNE TABLE Unicode -- voir la remarque en tete de fichier sur ce
// que ce choix laisse de cote (la correspondance IDNA/UTS46).

[[nodiscard]] std::optional<std::string> punycode_encode(const std::u32string& input) {
  constexpr uint32_t kBase = 36, kTMin = 1, kTMax = 26, kSkew = 38, kDamp = 700,
                      kInitialBias = 72, kInitialN = 128;

  auto adapt = [](uint32_t delta, uint32_t num_points, bool first_time) {
    delta = first_time ? delta / kDamp : delta / 2;
    delta += delta / num_points;
    uint32_t k = 0;
    while (delta > ((kBase - kTMin) * kTMax) / 2) {
      delta /= (kBase - kTMin);
      k += kBase;
    }
    return k + (((kBase - kTMin + 1) * delta) / (delta + kSkew));
  };
  auto basic_digit = [](uint32_t d) -> char {
    return d < 26 ? static_cast<char>('a' + d) : static_cast<char>('0' + (d - 26));
  };

  std::string output;
  uint32_t n = kInitialN, delta = 0, bias = kInitialBias;
  size_t h = 0;
  for (char32_t c : input) {
    if (static_cast<uint32_t>(c) < 0x80) {
      output += static_cast<char>(c);
      ++h;
    }
  }
  const size_t b = h;
  if (b > 0) output += '-';
  size_t handled = h;

  while (handled < input.size()) {
    uint32_t m = 0xFFFFFFFFu;
    for (char32_t c : input) {
      const auto cv = static_cast<uint32_t>(c);
      if (cv >= n && cv < m) m = cv;
    }
    if (m == 0xFFFFFFFFu) return std::nullopt;  // defensif : ne devrait jamais arriver
    if (m - n > (0xFFFFFFFFu - delta) / (static_cast<uint32_t>(handled) + 1)) return std::nullopt;
    delta += (m - n) * (static_cast<uint32_t>(handled) + 1);
    n = m;

    for (char32_t c : input) {
      const auto cv = static_cast<uint32_t>(c);
      if (cv < n) {
        ++delta;
        if (delta == 0) return std::nullopt;  // debordement
      }
      if (cv == n) {
        uint32_t q = delta;
        for (uint32_t k = kBase;; k += kBase) {
          const uint32_t t = (k <= bias) ? kTMin : (k >= bias + kTMax ? kTMax : k - bias);
          if (q < t) break;
          output += basic_digit(t + (q - t) % (kBase - t));
          q = (q - t) / (kBase - t);
        }
        output += basic_digit(q);
        bias = adapt(delta, static_cast<uint32_t>(handled) + 1, handled == b);
        delta = 0;
        ++handled;
      }
    }
    ++delta;
    ++n;
  }
  return output;
}

// --------------------------------------------------------------- domaine -> ASCII
//
// Version reduite de « domain to ASCII » (section 3.3) : un domaine
// entierement ASCII est simplement mis en minuscules (c'est deja tout le
// comportement du Standard dans ce cas -- voir la citation en tete de
// fichier). Un domaine avec au moins un point de code non-ASCII est decoupe
// en labels sur U+002E SEULEMENT (les separateurs pleine chasse U+3002/
// U+FF0E/U+FF61 exigent la table IDNA, absente ici -- lacune nommee), et
// chaque label non-ASCII est encode en Punycode avec le prefixe "xn--".

[[nodiscard]] std::optional<std::string> domain_to_ascii(const std::string& decoded) {
  bool all_ascii = true;
  for (unsigned char b : decoded) {
    if (b >= 0x80) {
      all_ascii = false;
      break;
    }
  }

  std::string result;
  if (all_ascii) {
    result.reserve(decoded.size());
    for (unsigned char c : decoded) result += static_cast<char>(ascii_lower(c));
  } else {
    std::vector<char32_t> codepoints;
    size_t i = 0;
    while (i < decoded.size()) {
      char32_t cp = 0;
      i += sshos::utf8_decode(decoded, i, cp);
      codepoints.push_back(cp);
    }
    std::vector<std::u32string> labels(1);
    for (char32_t cp : codepoints) {
      if (cp == U'.') {
        labels.emplace_back();
      } else {
        labels.back().push_back(cp);
      }
    }
    for (size_t li = 0; li < labels.size(); ++li) {
      if (li != 0) result += '.';
      const std::u32string& label = labels[li];
      bool label_ascii = true;
      for (char32_t cp : label) {
        if (static_cast<uint32_t>(cp) >= 0x80) {
          label_ascii = false;
          break;
        }
      }
      if (label_ascii) {
        for (char32_t cp : label) result += static_cast<char>(ascii_lower(static_cast<int>(cp)));
      } else {
        std::u32string folded;
        folded.reserve(label.size());
        for (char32_t cp : label) {
          folded.push_back(static_cast<uint32_t>(cp) < 0x80
                                ? static_cast<char32_t>(ascii_lower(static_cast<int>(cp)))
                                : cp);
        }
        auto encoded = punycode_encode(folded);
        if (!encoded) return std::nullopt;
        result += "xn--";
        result += *encoded;
      }
    }
  }

  // MUTATION EQUIVALENTE, DECLAREE (campagne de la tache 8) : retirer cette
  // garde ne change le comportement observable d'AUCUN cas. Elle transcrit
  // « if result is the empty string, return failure » du Standard (§3.3),
  // mais dans CETTE implementation -- sans la table UTS46 qui peut IGNORER
  // un point de code (le realiser vide) -- `result` ne peut jamais devenir
  // vide a partir d'une entree non vide : la branche ASCII recopie chaque
  // octet un pour un, et la branche non-ASCII prefixe toujours "xn--" (au
  // moins 4 caracteres) des qu'un label contient un point de code non-ASCII.
  // Gardee malgre tout : elle documente l'invariant du Standard, et
  // deviendrait, le jour ou l'ignorance de points de code serait implementee
  // (voir l'en-tete de ce fichier), exactement le point ou elle redeviendrait
  // observable.
  if (result.empty()) return std::nullopt;
  for (unsigned char b : result) {
    if (is_forbidden_domain_code_point(b)) return std::nullopt;
  }
  return result;
}

[[nodiscard]] bool ends_in_a_number(const std::string& s) {
  auto parts = strict_split(s, '.');
  if (!parts.empty() && parts.back().empty()) parts.pop_back();
  if (parts.empty()) return false;
  std::string_view last = parts.back();
  if (!last.empty()) {
    bool all_digits = true;
    for (char c : last) {
      if (!ascii_digit(static_cast<unsigned char>(c))) {
        all_digits = false;
        break;
      }
    }
    if (all_digits) return true;
  }
  return parse_ipv4_number(last).has_value();
}

// L'analyseur d'hote (section 3.5). isOpaque vaut « url n'est pas special ».
[[nodiscard]] std::optional<std::string> parse_host(std::string_view raw, bool is_special) {
  if (!raw.empty() && raw.front() == '[') {
    if (raw.back() != ']') return std::nullopt;
    auto addr = parse_ipv6(raw.substr(1, raw.size() - 2));
    if (!addr) return std::nullopt;
    return "[" + serialize_ipv6(*addr) + "]";
  }
  if (!is_special) {
    // L'hote opaque n'est jamais mis en correspondance IDNA : il est
    // pourcent-encode tel quel, apres verification des points de code
    // interdits sur l'ENTREE BRUTE (pas de decodage pourcentuel prealable).
    for (unsigned char b : raw) {
      if (is_forbidden_host_code_point(b)) return std::nullopt;
    }
    return percent_encode(raw, in_c0_set);
  }
  // MUTATION EQUIVALENTE, DECLAREE (campagne de la tache 8) : les TROIS
  // sites d'appel de parse_host(_, is_special=true) -- l'etat "host" (deux
  // fois) et l'etat "file host" -- excluent DEJA le tampon vide avant
  // d'appeler cette fonction (soit inconditionnellement, soit par un
  // « else » separe). Cette garde retranscrit fidelement l'assertion du
  // Standard (§3.5, « Assert: input is not the empty string »), mais rien
  // dans ce fichier ne peut jamais l'atteindre avec `raw` vide -- elle est
  // donc une seconde ligne de defense pour un appelant FUTUR de cette
  // fonction anonyme, pas un chemin observable aujourd'hui.
  if (raw.empty()) return std::nullopt;

  const std::string decoded = percent_decode(raw);
  auto ascii_domain = domain_to_ascii(decoded);
  if (!ascii_domain) return std::nullopt;
  if (ends_in_a_number(*ascii_domain)) {
    auto ipv4 = parse_ipv4(*ascii_domain);
    if (!ipv4) return std::nullopt;
    return serialize_ipv4(*ipv4);
  }
  return ascii_domain;
}

// ------------------------------------------------------------- segments de chemin

[[nodiscard]] bool is_windows_drive_letter(std::string_view s) {
  return s.size() == 2 && ascii_alpha(static_cast<unsigned char>(s[0])) &&
         (s[1] == ':' || s[1] == '|');
}
[[nodiscard]] bool is_normalized_windows_drive_letter(std::string_view s) {
  return is_windows_drive_letter(s) && s[1] == ':';
}
[[nodiscard]] bool starts_with_windows_drive_letter(std::string_view s) {
  if (s.size() < 2 || !is_windows_drive_letter(s.substr(0, 2))) return false;
  if (s.size() == 2) return true;
  const char c = s[2];
  return c == '/' || c == '\\' || c == '?' || c == '#';
}
[[nodiscard]] bool is_single_dot_segment(std::string_view s) {
  return s == "." || ci_equals(s, "%2e");
}
[[nodiscard]] bool is_double_dot_segment(std::string_view s) {
  return s == ".." || ci_equals(s, ".%2e") || ci_equals(s, "%2e.") || ci_equals(s, "%2e%2e");
}

// -------------------------------------------------------------------- construction
//
// Representation de travail d'une URL en cours d'analyse. Convertie en
// sshos::web::Url public par finalize() une fois l'analyse terminee -- voir
// has_opaque_path() ci-dessous pour la preuve qu'aucun indicateur "opaque"
// supplementaire n'est necessaire dans le type PUBLIC.

struct Building {
  std::string scheme;
  std::string username, password;
  bool has_host = false;
  std::string host;
  std::string port;
  bool opaque_path = false;
  std::string opaque_value;
  std::vector<std::string> segments;
  bool has_query = false;
  std::string query;
  bool has_fragment = false;
  std::string fragment;
};

// Chemin non opaque avec autorite absente ⟹ au moins un segment a ete
// pousse (meme vide) des que l'etat "path" est entre une seule fois --
// c'est toujours le cas pour ce cas de figure. Un chemin joint qui commence
// par '/' est donc TOUJOURS non opaque, et un chemin opaque ne commence
// JAMAIS par '/' (c'est precisement la condition qui route vers l'etat
// "opaque path" a l'analyse). D'ou : has_host==false et path vide, ou path
// ne commencant pas par '/', ⟺ chemin opaque. Aucun champ supplementaire
// n'est necessaire pour retrouver cette information depuis un Url deja
// fini (utilise pour cloner le chemin d'une base).
[[nodiscard]] bool has_opaque_path(const Url& u) {
  return !u.has_host && (u.path.empty() || u.path.front() != '/');
}

[[nodiscard]] std::vector<std::string> split_path_segments(const std::string& joined) {
  std::vector<std::string> out;
  if (joined.empty()) return out;
  size_t start = 1;  // joined commence par '/' quand elle n'est pas vide -- voir plus haut
  for (size_t i = 1; i <= joined.size(); ++i) {
    if (i == joined.size() || joined[i] == '/') {
      out.push_back(joined.substr(start, i - start));
      start = i + 1;
    }
  }
  return out;
}

void shorten_path(Building& u) {
  if (u.scheme == "file" && u.segments.size() == 1 &&
      is_normalized_windows_drive_letter(u.segments[0])) {
    return;
  }
  if (!u.segments.empty()) u.segments.pop_back();
}

Url finalize(const Building& b) {
  Url out;
  out.scheme = b.scheme;
  out.username = b.username;
  out.password = b.password;
  out.has_host = b.has_host;
  out.host = b.host;
  out.port = b.port;
  if (b.opaque_path) {
    out.path = b.opaque_value;
  } else {
    std::string p;
    for (const auto& seg : b.segments) {
      p += '/';
      p += seg;
    }
    out.path = p;
  }
  out.has_query = b.has_query;
  out.query = b.query;
  out.has_fragment = b.has_fragment;
  out.fragment = b.fragment;
  return out;
}

[[nodiscard]] std::string preprocess(std::string_view input) {
  size_t start = 0, end = input.size();
  auto is_c0_or_space = [](unsigned char c) { return c <= 0x1F || c == 0x20; };
  while (start < end && is_c0_or_space(static_cast<unsigned char>(input[start]))) ++start;
  while (end > start && is_c0_or_space(static_cast<unsigned char>(input[end - 1]))) --end;
  std::string out;
  out.reserve(end - start);
  for (size_t i = start; i < end; ++i) {
    const unsigned char c = static_cast<unsigned char>(input[i]);
    if (c == '\t' || c == '\n' || c == '\r') continue;
    out += static_cast<char>(c);
  }
  return out;
}

enum class State {
  SchemeStart,
  Scheme,
  NoScheme,
  SpecialRelativeOrAuthority,
  PathOrAuthority,
  Relative,
  RelativeSlash,
  SpecialAuthoritySlashes,
  SpecialAuthorityIgnoreSlashes,
  Authority,
  Host,
  Port,
  File,
  FileSlash,
  FileHost,
  PathStart,
  Path,
  OpaquePath,
  Query,
  Fragment,
};

}  // namespace

std::string Url::serialize() const {
  std::string out = scheme + ":";
  if (has_host) {
    out += "//";
    if (!username.empty() || !password.empty()) {
      out += username;
      if (!password.empty()) {
        out += ':';
        out += password;
      }
      out += '@';
    }
    out += host;
    if (!port.empty()) {
      out += ':';
      out += port;
    }
  } else if (path.size() >= 2 && path[0] == '/' && path[1] == '/') {
    // Empeche qu'un chemin non-opaque sans autorite commencant par deux
    // barres ne se relise, une fois serialise, comme une autorite vide --
    // voir « URL serializing » (section 4.5) : web+demo:/.//p ne redevient
    // jamais web+demo://p.
    out += "/.";
  }
  out += path;
  if (has_query) {
    out += '?';
    out += query;
  }
  if (has_fragment) {
    out += '#';
    out += fragment;
  }
  return out;
}

// L'ANALYSEUR DE BASE (section 4.4 du Standard), sans les arguments
// reserves aux API du navigateur (encoding, url/state override : jamais
// utilises hors des mutateurs de la classe Location, absents de ce projet).
//
// Le pointeur du Standard porte sur des POINTS DE CODE ; celui-ci porte sur
// des OCTETS du meme buffer UTF-8. C'est equivalent ici : tous les
// delimiteurs testes sont ASCII, et un octet de suite/tete UTF-8 (>= 0x80)
// ne peut jamais en etre un. Un « buffer » qui accumule du texte est donc
// une simple sous-chaine d'octets contigue de l'entree, et « reculer le
// pointeur de la longueur en points de code de buffer » (etat "authority")
// se traduit exactement par reculer de sa longueur en OCTETS, puisque
// buffer EST cette sous-chaine.
std::optional<Url> parse_url(std::string_view input, const Url* base) {
  const std::string buf = preprocess(input);

  Building u;
  State state = State::SchemeStart;
  std::string buffer;
  bool at_sign_seen = false, inside_brackets = false, password_token_seen = false;

  long pos = 0;
  const long len = static_cast<long>(buf.size());
  auto cur = [&]() -> int {
    if (pos < 0 || pos >= len) return -1;
    return static_cast<unsigned char>(buf[static_cast<size_t>(pos)]);
  };
  auto remaining = [&]() -> std::string_view {
    long from = pos + 1;
    if (from >= len) return {};
    if (from < 0) from = 0;
    return std::string_view(buf).substr(static_cast<size_t>(from));
  };
  auto from_here = [&]() -> std::string_view {
    if (pos >= len) return {};
    const long from = pos < 0 ? 0 : pos;
    return std::string_view(buf).substr(static_cast<size_t>(from));
  };
  auto is_special = [&]() { return is_special_scheme(u.scheme); };

  for (;;) {
    const int c = cur();
    switch (state) {
      case State::SchemeStart: {
        if (ascii_alpha(c)) {
          buffer += static_cast<char>(ascii_lower(c));
          state = State::Scheme;
        } else {
          state = State::NoScheme;
          --pos;
        }
        break;
      }

      case State::Scheme: {
        if (ascii_alnum(c) || c == '+' || c == '-' || c == '.') {
          buffer += static_cast<char>(ascii_lower(c));
        } else if (c == ':') {
          u.scheme = buffer;
          buffer.clear();
          if (u.scheme == "file") {
            state = State::File;
          } else if (is_special() && base && base->scheme == u.scheme) {
            state = State::SpecialRelativeOrAuthority;
          } else if (is_special()) {
            state = State::SpecialAuthoritySlashes;
          } else if (!remaining().empty() && remaining()[0] == '/') {
            state = State::PathOrAuthority;
            ++pos;
          } else {
            u.opaque_path = true;
            state = State::OpaquePath;
          }
        } else {
          state = State::NoScheme;
          buffer.clear();
          pos = -1;  // « recommencer depuis le premier point de code » : le
                     // +1 de fin de tour ramene bien pos a 0 ensuite.
        }
        break;
      }

      case State::NoScheme: {
        const bool base_opaque = base != nullptr && has_opaque_path(*base);
        if (base == nullptr || (base_opaque && c != '#')) {
          return std::nullopt;
        } else if (base_opaque && c == '#') {
          u.scheme = base->scheme;
          u.opaque_path = true;
          u.opaque_value = base->path;
          u.has_query = base->has_query;
          u.query = base->query;
          u.has_fragment = true;
          u.fragment.clear();
          state = State::Fragment;
        } else if (base->scheme != "file") {
          state = State::Relative;
          --pos;
        } else {
          state = State::File;
          --pos;
        }
        break;
      }

      case State::SpecialRelativeOrAuthority: {
        if (c == '/' && !remaining().empty() && remaining()[0] == '/') {
          state = State::SpecialAuthorityIgnoreSlashes;
          ++pos;
        } else {
          state = State::Relative;
          --pos;
        }
        break;
      }

      case State::PathOrAuthority: {
        if (c == '/') {
          state = State::Authority;
        } else {
          state = State::Path;
          --pos;
        }
        break;
      }

      case State::Relative: {
        u.scheme = base->scheme;
        if (c == '/') {
          state = State::RelativeSlash;
        } else if (is_special() && c == '\\') {
          state = State::RelativeSlash;
        } else {
          u.username = base->username;
          u.password = base->password;
          u.has_host = base->has_host;
          u.host = base->host;
          u.port = base->port;
          u.opaque_path = false;
          u.segments = split_path_segments(base->path);
          u.has_query = base->has_query;
          u.query = base->query;
          if (c == '?') {
            u.has_query = true;
            u.query.clear();
            state = State::Query;
          } else if (c == '#') {
            u.has_fragment = true;
            u.fragment.clear();
            state = State::Fragment;
          } else if (c != -1) {
            u.has_query = false;
            u.query.clear();
            shorten_path(u);
            state = State::Path;
            --pos;
          }
        }
        break;
      }

      case State::RelativeSlash: {
        if (is_special() && (c == '/' || c == '\\')) {
          state = State::SpecialAuthorityIgnoreSlashes;
        } else if (c == '/') {
          state = State::Authority;
        } else {
          u.username = base->username;
          u.password = base->password;
          u.has_host = base->has_host;
          u.host = base->host;
          u.port = base->port;
          state = State::Path;
          --pos;
        }
        break;
      }

      case State::SpecialAuthoritySlashes: {
        if (c == '/' && !remaining().empty() && remaining()[0] == '/') {
          state = State::SpecialAuthorityIgnoreSlashes;
          ++pos;
        } else {
          state = State::SpecialAuthorityIgnoreSlashes;
          --pos;
        }
        break;
      }

      case State::SpecialAuthorityIgnoreSlashes: {
        if (c != '/' && c != '\\') {
          state = State::Authority;
          --pos;
        }
        break;
      }

      case State::Authority: {
        const bool boundary =
            c == -1 || c == '/' || c == '?' || c == '#' || (is_special() && c == '\\');
        if (c == '@') {
          if (at_sign_seen) buffer = "%40" + buffer;
          at_sign_seen = true;
          for (unsigned char ch : buffer) {
            if (ch == ':' && !password_token_seen) {
              password_token_seen = true;
              continue;
            }
            const std::string enc =
                percent_encode(std::string_view(reinterpret_cast<const char*>(&ch), 1),
                                in_userinfo_set);
            if (password_token_seen) {
              u.password += enc;
            } else {
              u.username += enc;
            }
          }
          buffer.clear();
        } else if (boundary) {
          if (at_sign_seen && buffer.empty()) return std::nullopt;
          pos -= static_cast<long>(buffer.size()) + 1;
          buffer.clear();
          state = State::Host;
        } else {
          buffer += static_cast<char>(c);
        }
        break;
      }

      case State::Host: {
        if (c == ':' && !inside_brackets) {
          if (buffer.empty()) return std::nullopt;
          auto host = parse_host(buffer, is_special());
          if (!host) return std::nullopt;
          u.has_host = true;
          u.host = *host;
          buffer.clear();
          state = State::Port;
        } else if (c == -1 || c == '/' || c == '?' || c == '#' ||
                   (is_special() && c == '\\')) {
          --pos;
          // MUTATION EQUIVALENTE, DECLAREE (campagne de la tache 8) :
          // retirer cette ligne ne change rien d'observable -- quand url
          // est special et buffer est vide, parse_host(_, is_special=true)
          // refuse LUI-MEME l'entree vide (sa propre garde, un peu plus
          // haut dans ce fichier, elle aussi declaree equivalente et pour
          // la raison symetrique : chacune des deux gardes rend l'autre
          // inobservable ICI). Gardee comme defense en profondeur : c'est
          // le Standard lui-meme (§3.5, « host-missing validation error »)
          // qui place ce controle a CET endroit precis, avant meme
          // l'analyse d'hote.
          if (is_special() && buffer.empty()) return std::nullopt;
          auto host = parse_host(buffer, is_special());
          if (!host) return std::nullopt;
          u.has_host = true;
          u.host = *host;
          buffer.clear();
          state = State::PathStart;
        } else {
          if (c == '[') inside_brackets = true;
          if (c == ']') inside_brackets = false;
          buffer += static_cast<char>(c);
        }
        break;
      }

      case State::Port: {
        if (ascii_digit(c)) {
          buffer += static_cast<char>(c);
        } else if (c == -1 || c == '/' || c == '?' || c == '#' ||
                   (is_special() && c == '\\')) {
          if (!buffer.empty()) {
            // Un port peut porter des zeros en tete sans limite ("f:00080"
            // vaut 80) : la LONGUEUR du tampon ne dit donc rien a elle
            // seule sur la valeur. On accumule en saturant des que la
            // valeur depasse deja la plage 16 bits -- elle ne peut plus
            // redescendre en dessous, et `long` ne deborde jamais (le
            // palier de saturation est choisi tres en dessous de son
            // plafond).
            long port_value = 0;
            for (char ch : buffer) {
              port_value = port_value * 10 + (ch - '0');
              if (port_value > 65535) port_value = 999999;
            }
            // MUTATION EQUIVALENTE, DECLAREE (campagne de la tache 8) :
            // relacher ce seuil a 65536 ne change rien -- la boucle
            // ci-dessus SATURE port_value a 999999 des le premier
            // franchissement de 65535, donc en sortie de boucle il ne peut
            // valoir QUE l'une de deux choses : une valeur <= 65535 (les
            // deux seuils la laissent passer identiquement), ou 999999
            // (qui reste > 65536 aussi bien que > 65535). La valeur 65536
            // elle-meme n'existe jamais a ce point du programme.
            if (port_value > 65535) return std::nullopt;
            const int def = default_port_for(u.scheme);
            if (def >= 0 && port_value == def) {
              u.port.clear();
            } else {
              u.port = std::to_string(port_value);
            }
            buffer.clear();
          }
          state = State::PathStart;
          --pos;
        } else {
          return std::nullopt;
        }
        break;
      }

      case State::File: {
        u.scheme = "file";
        u.has_host = true;
        u.host.clear();
        if (c == '/' || c == '\\') {
          state = State::FileSlash;
        } else if (base != nullptr && base->scheme == "file") {
          u.has_host = base->has_host;
          u.host = base->host;
          u.opaque_path = false;
          u.segments = split_path_segments(base->path);
          u.has_query = base->has_query;
          u.query = base->query;
          if (c == '?') {
            u.has_query = true;
            u.query.clear();
            state = State::Query;
          } else if (c == '#') {
            u.has_fragment = true;
            u.fragment.clear();
            state = State::Fragment;
          } else if (c != -1) {
            u.has_query = false;
            u.query.clear();
            if (!starts_with_windows_drive_letter(from_here())) {
              shorten_path(u);
            } else {
              u.segments.clear();
            }
            state = State::Path;
            --pos;
          }
        } else {
          state = State::Path;
          --pos;
        }
        break;
      }

      case State::FileSlash: {
        if (c == '/' || c == '\\') {
          state = State::FileHost;
        } else {
          if (base != nullptr && base->scheme == "file") {
            u.has_host = true;
            u.host = base->host;
            const auto base_segments = split_path_segments(base->path);
            if (!starts_with_windows_drive_letter(from_here()) && !base_segments.empty() &&
                is_normalized_windows_drive_letter(base_segments[0])) {
              u.segments.push_back(base_segments[0]);
            }
          }
          state = State::Path;
          --pos;
        }
        break;
      }

      case State::FileHost: {
        if (c == -1 || c == '/' || c == '\\' || c == '?' || c == '#') {
          --pos;
          if (is_windows_drive_letter(buffer)) {
            // Le tampon n'est PAS remis a zero : l'etat "path" le reutilise
            // comme premier segment (quirk de lettre de lecteur Windows).
            state = State::Path;
          } else if (buffer.empty()) {
            u.has_host = true;
            u.host.clear();
            state = State::PathStart;
          } else {
            auto host = parse_host(buffer, true);
            if (!host) return std::nullopt;
            u.has_host = true;
            u.host = (*host == "localhost") ? "" : *host;
            buffer.clear();
            state = State::PathStart;
          }
        } else {
          buffer += static_cast<char>(c);
        }
        break;
      }

      case State::PathStart: {
        if (is_special()) {
          state = State::Path;
          if (c != '/' && c != '\\') --pos;
        } else if (c == '?') {
          u.has_query = true;
          u.query.clear();
          state = State::Query;
        } else if (c == '#') {
          u.has_fragment = true;
          u.fragment.clear();
          state = State::Fragment;
        } else if (c != -1) {
          state = State::Path;
          if (c != '/') --pos;
        }
        break;
      }

      case State::Path: {
        const bool boundary =
            c == -1 || c == '/' || (is_special() && c == '\\') || c == '?' || c == '#';
        if (boundary) {
          if (is_double_dot_segment(buffer)) {
            shorten_path(u);
            if (!(c == '/' || (is_special() && c == '\\'))) u.segments.emplace_back();
          } else if (is_single_dot_segment(buffer)) {
            if (!(c == '/' || (is_special() && c == '\\'))) u.segments.emplace_back();
          } else {
            if (u.scheme == "file" && u.segments.empty() && is_windows_drive_letter(buffer)) {
              buffer[1] = ':';
            }
            u.segments.push_back(buffer);
          }
          buffer.clear();
          if (c == '?') {
            u.has_query = true;
            u.query.clear();
            state = State::Query;
          }
          if (c == '#') {
            u.has_fragment = true;
            u.fragment.clear();
            state = State::Fragment;
          }
        } else {
          buffer += percent_encode(
              std::string_view(&buf[static_cast<size_t>(pos)], 1), in_path_set);
        }
        break;
      }

      case State::OpaquePath: {
        if (c == '?') {
          u.has_query = true;
          u.query.clear();
          state = State::Query;
        } else if (c == '#') {
          u.has_fragment = true;
          u.fragment.clear();
          state = State::Fragment;
        } else if (c == ' ') {
          const bool before_query_or_fragment =
              !remaining().empty() && (remaining()[0] == '?' || remaining()[0] == '#');
          u.opaque_value += before_query_or_fragment ? "%20" : " ";
        } else if (c != -1) {
          u.opaque_value += percent_encode(
              std::string_view(&buf[static_cast<size_t>(pos)], 1), in_c0_set);
        }
        break;
      }

      case State::Query: {
        if (c == '#' || c == -1) {
          bool (*const pred)(unsigned char) = is_special() ? in_special_query_set : in_query_set;
          u.query += percent_encode(buffer, pred);
          buffer.clear();
          if (c == '#') {
            u.has_fragment = true;
            u.fragment.clear();
            state = State::Fragment;
          }
        } else {
          buffer += static_cast<char>(c);
        }
        break;
      }

      case State::Fragment: {
        if (c != -1) {
          u.fragment += percent_encode(
              std::string_view(&buf[static_cast<size_t>(pos)], 1), in_fragment_set);
        }
        break;
      }
    }

    if (pos >= len) break;
    ++pos;
  }

  return finalize(u);
}

}  // namespace sshos::web
