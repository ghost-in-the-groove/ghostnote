// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/display_geometry.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/svg.hpp>

#include <cstdint>
#include <format>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

namespace ghostnote::notation {

namespace {

// At most three decimals, no trailing zeros, no "-0".
std::string number(double value) {
    std::string text = std::format("{:.3f}", value);
    while (text.back() == '0') {
        text.pop_back();
    }
    if (text.back() == '.') {
        text.pop_back();
    }
    return text == "-0" ? "0" : text;
}

std::string escapeAttribute(std::string_view text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&':
            out += "&amp;";
            break;
        case '"':
            out += "&quot;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        default:
            // XML allows no other control character, in any form.
            if (static_cast<unsigned char>(c) >= 0x20 || c == '\t' || c == '\n' || c == '\r') {
                out += c;
            }
        }
    }
    return out;
}

std::string point(const Point& p) {
    return number(p.x) + "," + number(p.y);
}

std::string_view anchor(TextAlign align) {
    switch (align) {
    case TextAlign::Left:
        return "start";
    case TextAlign::Right:
        return "end";
    case TextAlign::Centre:
        break;
    }
    return "middle";
}

// What the style of a text adds for its face.
std::string_view faceStyle(TextFace face) {
    switch (face) {
    case TextFace::Italic:
        return ";font-style:italic";
    case TextFace::Bold:
        return ";font-weight:bold";
    case TextFace::Regular:
        break;
    }
    return "";
}

constexpr std::uint32_t kPaper = 0xffffff;

constexpr std::uint32_t kFaint = 0x808080; // of what is seen on request (ADR-0495)

// ` fill="#1d5a96"` for each of `attributes`, for an item of a symbol with a
// colour of its own; nothing for the others, black as the group they are in.
std::string tint(const SymbolColours& colours, Role role,
                 std::initializer_list<std::string_view> attributes) {
    const std::optional<SymbolKind> kind = symbolKind(role);
    const auto ink = role == Role::PlayedStroke ? std::optional(kFaint)
                     : kind                     ? colours[*kind].on(kPaper)
                                                : std::nullopt;
    std::string text;
    if (ink) {
        for (const std::string_view attribute : attributes) {
            text += std::format(R"( {}="#{:06x}")", attribute, *ink);
        }
    }
    return text;
}

void writeCurve(std::string& svg, const CurveItem& curve, const SymbolColours& colours) {
    const std::string_view role = roleName(curve.role);
    const auto lens = curveLens(curve);
    if (!lens) {
        svg += std::format(R"(<path class="{}"{} fill="none" stroke-width="{}" d="M{} C{} {} {}"/>)"
                           "\n",
                           role, tint(colours, curve.role, {"stroke"}), number(curve.thickness),
                           point(curve.from), point(curve.control1), point(curve.control2),
                           point(curve.to));
        return;
    }
    svg += std::format(
        R"(<path class="{}"{} stroke-width="{}" stroke-linejoin="round" d="M{} C{} {} {} C{} {} {}Z"/>)"
        "\n",
        role, tint(colours, curve.role, {"fill", "stroke"}), number(curve.endThickness),
        point(curve.from), point(lens->upper1), point(lens->upper2), point(curve.to),
        point(lens->lower1), point(lens->lower2), point(curve.from));
}

} // namespace

std::string toSvg(const DisplayList& list, const SvgOptions& options) {
    const double x = -options.margin;
    const double y = list.top - options.margin;
    const double width = list.width + 2 * options.margin;
    const double height = list.bottom - list.top + 2 * options.margin;
    std::string svg = std::format(
        R"(<svg xmlns="http://www.w3.org/2000/svg" width="{}" height="{}" viewBox="{} {} {} {}">)"
        "\n",
        number(width * options.staffSpace), number(height * options.staffSpace), number(x),
        number(y), number(width), number(height));
    const std::string family = escapeAttribute(options.fontFamily);
    svg += "<style>";
    if (!options.fontUrl.empty()) {
        svg += std::format(R"(@font-face{{font-family:"{}";src:url("{}")}})", family,
                           escapeAttribute(options.fontUrl));
    }
    svg += std::format(R"(text{{font-family:"{}";font-size:4px}})", family);
    svg += R"(text.t{font-family:Arial,Helvetica,sans-serif})";
    svg += "</style>\n";
    svg += std::format(R"(<rect x="{}" y="{}" width="{}" height="{}" fill="white"/>)"
                       "\n",
                       number(x), number(y), number(width), number(height));
    svg += "<g fill=\"black\" stroke=\"black\">\n";
    for (const LineItem& line : list.lines) {
        const std::string dash =
            line.dash > 0.0 ? std::format(R"( stroke-dasharray="{}")", number(line.dash)) : "";
        svg += std::format(
            R"(<line class="{}"{} x1="{}" y1="{}" x2="{}" y2="{}" stroke-width="{}"{}/>)"
            "\n",
            roleName(line.role), tint(options.colours, line.role, {"stroke"}), number(line.from.x),
            number(line.from.y), number(line.to.x), number(line.to.y), number(line.thickness),
            dash);
    }
    for (const BeamItem& beam : list.beams) {
        const BeamQuad quad = beamQuad(beam);
        svg += std::format(
            R"(<polygon class="beam" stroke="none" points="{},{} {},{} {},{} {},{}"/>)"
            "\n",
            number(quad.corners[0].x), number(quad.corners[0].y), number(quad.corners[1].x),
            number(quad.corners[1].y), number(quad.corners[2].x), number(quad.corners[2].y),
            number(quad.corners[3].x), number(quad.corners[3].y));
    }
    for (const GlyphItem& glyph : list.glyphs) {
        const std::string size = glyph.scale == 1.0 ? std::string()
                                                    : std::format(R"( style="font-size:{}px")",
                                                                  number(4.0 * glyph.scale));
        svg += std::format(R"(<text class="{}"{} x="{}" y="{}"{} stroke="none">&#x{:X};</text>)"
                           "\n",
                           roleName(glyph.role), tint(options.colours, glyph.role, {"fill"}),
                           number(glyph.origin.x), number(glyph.origin.y), size,
                           static_cast<std::uint32_t>(codepoint(glyph.glyph)));
    }
    for (const TextItem& text : list.texts) {
        if (text.knockout) {
            const Rect box = textKnockoutBox(text);
            svg += std::format(
                R"(<rect class="knockout" x="{}" y="{}" width="{}" height="{}" fill="white" stroke="none"/>)"
                "\n",
                number(box.x), number(box.y), number(box.width), number(box.height));
        }
        svg += std::format(
            R"(<text class="t {}"{} x="{}" y="{}" style="font-size:{}px{}" text-anchor="{}" stroke="none">{}</text>)"
            "\n",
            roleName(text.role), tint(options.colours, text.role, {"fill"}), number(text.origin.x),
            number(text.origin.y), number(text.size), faceStyle(text.face), anchor(text.align),
            escapeAttribute(text.text));
    }
    for (const CurveItem& curve : list.curves) {
        writeCurve(svg, curve, options.colours);
    }
    for (const PolygonItem& polygon : list.polygons) {
        std::string points;
        for (const Point& p : polygon.points) {
            if (!points.empty()) {
                points += ' ';
            }
            points += point(p);
        }
        svg += std::format(R"(<polygon class="{}"{} stroke="none" points="{}"/>)"
                           "\n",
                           roleName(polygon.role), tint(options.colours, polygon.role, {"fill"}),
                           points);
    }
    svg += "</g>\n</svg>\n";
    return svg;
}

} // namespace ghostnote::notation
