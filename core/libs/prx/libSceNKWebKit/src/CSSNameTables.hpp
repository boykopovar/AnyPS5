// https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/css/makevalues.pl
/*
 *
 *   This file is part of the WebKit project
 *
 *   Copyright (C) 1999 Waldo Bastian (bastian@kde.org)
 *   Copyright (C) 2007, 2012 Apple Inc. All rights reserved.
 *   Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 *   Copyright (C) 2010 Andras Becsi (abecsi@inf.u-szeged.hu), University of Szeged
 *
 *   This library is free software; you can redistribute it and/or
 *   modify it under the terms of the GNU Library General Public
 *   License as published by the Free Software Foundation; either
 *   version 2 of the License, or (at your option) any later version.
 *
 *   This library is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *   Library General Public License for more details.
 *
 *   You should have received a copy of the GNU Library General Public License
 *   along with this library; see the file COPYING.LIB.  If not, write to
 *   the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 *   Boston, MA 02110-1301, USA.
 */

// https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/css/makeprop.pl
/*
 *
 *   This file is part of the WebKit project
 *
 *   Copyright (C) 1999 Waldo Bastian (bastian@kde.org)
 *   Copyright (C) 2007-2018 Apple Inc. All rights reserved.
 *   Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 *   Copyright (C) 2010 Andras Becsi (abecsi@inf.u-szeged.hu), University of Szeged
 *   Copyright (C) 2013 Google Inc. All rights reserved.
 *
 *   This library is free software; you can redistribute it and/or
 *   modify it under the terms of the GNU Library General Public
 *   License as published by the Free Software Foundation; either
 *   version 2 of the License, or (at your option) any later version.
 *
 *   This library is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *   Library General Public License for more details.
 *
 *   You should have received a copy of the GNU Library General Public License
 *   along with this library; see the file COPYING.LIB.  If not, write to
 *   the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 *   Boston, MA 02110-1301, USA.
 */

#pragma once

#include <string_view>

namespace NKWebKit::CSSAbi {

inline constexpr std::string_view PropertyNames[] = {
    "color", "direction", "display", "font-family", "font-feature-settings", "font-size",
    "font-stretch", "font-style", "font-synthesis", "font-variant-alternates", "font-variant-caps",
    "font-variant-east-asian", "font-variant-ligatures", "font-variant-numeric",
    "font-variant-position", "font-weight", "text-orientation", "text-rendering", "writing-mode",
    "zoom", "-webkit-font-kerning", "-webkit-font-smoothing", "-webkit-locale",
    "-webkit-text-orientation", "-webkit-text-zoom", "letter-spacing", "align-content",
    "align-items", "align-self", "alignment-baseline", "all", "alt", "animation", "animation-delay",
    "animation-direction", "animation-duration", "animation-fill-mode", "animation-iteration-count",
    "animation-name", "animation-play-state", "animation-timing-function", "background",
    "background-attachment", "background-blend-mode", "background-clip", "background-color",
    "background-image", "background-origin", "background-position", "background-position-x",
    "background-position-y", "background-repeat", "background-repeat-x", "background-repeat-y",
    "background-size", "baseline-shift", "block-size", "border", "border-block",
    "border-block-color", "border-block-end", "border-block-end-color", "border-block-end-style",
    "border-block-end-width", "border-block-start", "border-block-start-color",
    "border-block-start-style", "border-block-start-width", "border-block-style",
    "border-block-width", "border-bottom", "border-bottom-color", "border-bottom-left-radius",
    "border-bottom-right-radius", "border-bottom-style", "border-bottom-width", "border-collapse",
    "border-color", "border-image", "border-image-outset", "border-image-repeat",
    "border-image-slice", "border-image-source", "border-image-width", "border-inline",
    "border-inline-color", "border-inline-end", "border-inline-end-color",
    "border-inline-end-style", "border-inline-end-width", "border-inline-start",
    "border-inline-start-color", "border-inline-start-style", "border-inline-start-width",
    "border-inline-style", "border-inline-width", "border-left", "border-left-color",
    "border-left-style", "border-left-width", "border-radius", "border-right", "border-right-color",
    "border-right-style", "border-right-width", "border-spacing", "border-style", "border-top",
    "border-top-color", "border-top-left-radius", "border-top-right-radius", "border-top-style",
    "border-top-width", "border-width", "bottom", "box-shadow", "box-sizing", "break-after",
    "break-before", "break-inside", "buffered-rendering", "caption-side", "caret-color", "clear",
    "clip", "clip-path", "clip-rule", "color-interpolation", "color-interpolation-filters",
    "color-profile", "color-rendering", "column-count", "column-fill", "column-gap", "column-rule",
    "column-rule-color", "column-rule-style", "column-rule-width", "column-span", "column-width",
    "columns", "content", "counter-increment", "counter-reset", "cursor", "cx", "cy",
    "dominant-baseline", "empty-cells", "enable-background", "fill", "fill-opacity", "fill-rule",
    "filter", "flex", "flex-basis", "flex-direction", "flex-flow", "flex-grow", "flex-shrink",
    "flex-wrap", "float", "flood-color", "flood-opacity", "font", "font-display", "font-variant",
    "gap", "glyph-orientation-horizontal", "glyph-orientation-vertical", "grid", "grid-area",
    "grid-auto-columns", "grid-auto-flow", "grid-auto-rows", "grid-column", "grid-column-end",
    "grid-column-start", "grid-row", "grid-row-end", "grid-row-start", "grid-template",
    "grid-template-areas", "grid-template-columns", "grid-template-rows", "hanging-punctuation",
    "height", "image-orientation", "image-rendering", "inline-size", "inset", "inset-block",
    "inset-block-end", "inset-block-start", "inset-inline", "inset-inline-end",
    "inset-inline-start", "isolation", "justify-content", "justify-items", "justify-self",
    "kerning", "left", "lighting-color", "line-break", "line-height", "list-style",
    "list-style-image", "list-style-position", "list-style-type", "margin", "margin-block",
    "margin-block-end", "margin-block-start", "margin-bottom", "margin-inline", "margin-inline-end",
    "margin-inline-start", "margin-left", "margin-right", "margin-top", "marker", "marker-end",
    "marker-mid", "marker-start", "mask", "mask-type", "max-block-size", "max-height",
    "max-inline-size", "max-width", "min-block-size", "min-height", "min-inline-size", "min-width",
    "mix-blend-mode", "object-fit", "object-position", "opacity", "order", "orphans", "outline",
    "outline-color", "outline-offset", "outline-style", "outline-width", "overflow",
    "overflow-wrap", "overflow-x", "overflow-y", "padding", "padding-block", "padding-block-end",
    "padding-block-start", "padding-bottom", "padding-inline", "padding-inline-end",
    "padding-inline-start", "padding-left", "padding-right", "padding-top", "page",
    "page-break-after", "page-break-before", "page-break-inside", "paint-order", "perspective",
    "perspective-origin", "perspective-origin-x", "perspective-origin-y", "place-content",
    "place-items", "place-self", "pointer-events", "position", "quotes", "r", "resize", "right",
    "row-gap", "rx", "ry", "scroll-behavior", "shape-image-threshold", "shape-margin",
    "shape-outside", "shape-rendering", "size", "speak-as", "src", "stop-color", "stop-opacity",
    "stroke", "stroke-color", "stroke-dasharray", "stroke-dashoffset", "stroke-linecap",
    "stroke-linejoin", "stroke-miterlimit", "stroke-opacity", "stroke-width", "tab-size",
    "table-layout", "text-align", "text-anchor", "text-decoration", "text-decoration-color",
    "text-decoration-line", "text-decoration-skip", "text-decoration-style",
    "text-decoration-thickness", "text-indent", "text-overflow", "text-shadow", "text-transform",
    "text-underline-offset", "text-underline-position", "top", "touch-action", "transform",
    "transform-box", "transform-origin", "transform-origin-x", "transform-origin-y",
    "transform-origin-z", "transform-style", "transition", "transition-delay",
    "transition-duration", "transition-property", "transition-timing-function", "unicode-bidi",
    "unicode-range", "vector-effect", "vertical-align", "visibility", "white-space", "widows",
    "width", "will-change", "word-break", "word-spacing", "word-wrap", "x", "y", "z-index",
    "-apple-color-filter", "-webkit-appearance", "-webkit-aspect-ratio",
    "-webkit-backface-visibility", "-webkit-background-clip", "-webkit-background-composite",
    "-webkit-background-origin", "-webkit-background-size", "-webkit-border-fit",
    "-webkit-border-horizontal-spacing", "-webkit-border-image", "-webkit-border-radius",
    "-webkit-border-vertical-spacing", "-webkit-box-align", "-webkit-box-decoration-break",
    "-webkit-box-direction", "-webkit-box-flex", "-webkit-box-flex-group", "-webkit-box-lines",
    "-webkit-box-ordinal-group", "-webkit-box-orient", "-webkit-box-pack", "-webkit-box-reflect",
    "-webkit-box-shadow", "-webkit-column-axis", "-webkit-column-break-after",
    "-webkit-column-break-before", "-webkit-column-break-inside", "-webkit-column-progression",
    "-webkit-font-size-delta", "-webkit-hyphenate-character", "-webkit-hyphenate-limit-after",
    "-webkit-hyphenate-limit-before", "-webkit-hyphenate-limit-lines", "-webkit-hyphens",
    "-webkit-initial-letter", "-webkit-line-align", "-webkit-line-box-contain",
    "-webkit-line-clamp", "-webkit-line-grid", "-webkit-line-snap", "-webkit-margin-after-collapse",
    "-webkit-margin-before-collapse", "-webkit-margin-bottom-collapse", "-webkit-margin-collapse",
    "-webkit-margin-top-collapse", "-webkit-marquee-direction", "-webkit-marquee-increment",
    "-webkit-marquee-repetition", "-webkit-marquee-speed", "-webkit-marquee-style", "-webkit-mask",
    "-webkit-mask-box-image", "-webkit-mask-box-image-outset", "-webkit-mask-box-image-repeat",
    "-webkit-mask-box-image-slice", "-webkit-mask-box-image-source", "-webkit-mask-box-image-width",
    "-webkit-mask-clip", "-webkit-mask-composite", "-webkit-mask-image", "-webkit-mask-origin",
    "-webkit-mask-position", "-webkit-mask-position-x", "-webkit-mask-position-y",
    "-webkit-mask-repeat", "-webkit-mask-repeat-x", "-webkit-mask-repeat-y", "-webkit-mask-size",
    "-webkit-mask-source-type", "-webkit-nbsp-mode", "-webkit-print-color-adjust",
    "-webkit-rtl-ordering", "-webkit-ruby-position", "-webkit-text-combine",
    "-webkit-text-decoration", "-webkit-text-decorations-in-effect", "-webkit-text-emphasis",
    "-webkit-text-emphasis-color", "-webkit-text-emphasis-position", "-webkit-text-emphasis-style",
    "-webkit-text-fill-color", "-webkit-text-security", "-webkit-text-stroke",
    "-webkit-text-stroke-color", "-webkit-text-stroke-width", "-webkit-transform-style",
    "-webkit-user-drag", "-webkit-user-modify", "-webkit-user-select",
};

inline constexpr std::string_view KeywordNames[] = {
    "inherit", "initial", "unset", "revert", "none", "hidden", "inset", "groove", "outset", "ridge",
    "dotted", "dashed", "solid", "double", "caption", "icon", "menu", "message-box",
    "small-caption", "-webkit-mini-control", "-webkit-small-control", "-webkit-control",
    "status-bar", "italic", "oblique", "all", "small-caps", "common-ligatures",
    "no-common-ligatures", "discretionary-ligatures", "no-discretionary-ligatures",
    "historical-ligatures", "no-historical-ligatures", "contextual", "no-contextual",
    "all-small-caps", "petite-caps", "all-petite-caps", "unicase", "titling-caps", "lining-nums",
    "oldstyle-nums", "proportional-nums", "tabular-nums", "diagonal-fractions", "stacked-fractions",
    "ordinal", "slashed-zero", "historical-forms", "jis78", "jis83", "jis90", "jis04", "simplified",
    "traditional", "full-width", "proportional-width", "ruby", "normal", "bold", "bolder",
    "lighter", "xx-small", "x-small", "small", "medium", "large", "x-large", "xx-large",
    "-webkit-xxx-large", "-webkit-ruby-text", "smaller", "larger", "wider", "narrower",
    "ultra-condensed", "extra-condensed", "condensed", "semi-condensed", "semi-expanded",
    "expanded", "extra-expanded", "ultra-expanded", "serif", "sans-serif", "cursive", "fantasy",
    "monospace", "-webkit-body", "-webkit-pictograph", "system-ui", "alpha", "aqua", "black",
    "blue", "fuchsia", "gray", "green", "lime", "maroon", "navy", "olive", "orange", "purple",
    "red", "silver", "teal", "white", "yellow", "transparent", "-webkit-link", "-webkit-activelink",
    "activeborder", "activecaption", "activetext", "appworkspace", "background", "buttonface",
    "buttonhighlight", "buttonshadow", "buttontext", "activebuttontext", "canvas", "canvastext",
    "captiontext", "field", "fieldtext", "graytext", "highlight", "highlighttext", "inactiveborder",
    "inactivecaption", "inactivecaptiontext", "infobackground", "infotext", "linktext", "luminance",
    "menutext", "scrollbar", "threeddarkshadow", "threedface", "threedhighlight",
    "threedlightshadow", "threedshadow", "visitedtext", "window", "windowframe", "windowtext",
    "-webkit-focus-ring-color", "currentcolor", "grey", "-webkit-text", "repeat", "repeat-x",
    "repeat-y", "no-repeat", "clear", "copy", "source-over", "source-in", "source-out",
    "source-atop", "destination-over", "destination-in", "destination-out", "destination-atop",
    "xor", "plus-darker", "plus-lighter", "baseline", "middle", "sub", "super", "text-top",
    "text-bottom", "top", "bottom", "-webkit-baseline-middle", "-webkit-auto", "left", "right",
    "center", "justify", "-webkit-left", "-webkit-right", "-webkit-center", "-webkit-match-parent",
    "inter-word", "distribute", "outside", "inside", "disc", "circle", "square", "decimal",
    "decimal-leading-zero", "arabic-indic", "binary", "bengali", "cambodian", "khmer", "devanagari",
    "gujarati", "gurmukhi", "kannada", "lower-hexadecimal", "lao", "malayalam", "mongolian",
    "myanmar", "octal", "oriya", "persian", "urdu", "telugu", "tibetan", "thai",
    "upper-hexadecimal", "lower-roman", "upper-roman", "lower-greek", "lower-alpha", "lower-latin",
    "upper-alpha", "upper-latin", "afar", "ethiopic-halehame-aa-et", "ethiopic-halehame-aa-er",
    "amharic", "ethiopic-halehame-am-et", "amharic-abegede", "ethiopic-abegede-am-et",
    "cjk-earthly-branch", "cjk-heavenly-stem", "ethiopic", "ethiopic-halehame-gez",
    "ethiopic-abegede", "ethiopic-abegede-gez", "hangul-consonant", "hangul", "lower-norwegian",
    "oromo", "ethiopic-halehame-om-et", "sidama", "ethiopic-halehame-sid-et", "somali",
    "ethiopic-halehame-so-et", "tigre", "ethiopic-halehame-tig", "tigrinya-er",
    "ethiopic-halehame-ti-er", "tigrinya-er-abegede", "ethiopic-abegede-ti-er", "tigrinya-et",
    "ethiopic-halehame-ti-et", "tigrinya-et-abegede", "ethiopic-abegede-ti-et", "upper-greek",
    "upper-norwegian", "asterisks", "footnotes", "hebrew", "armenian", "lower-armenian",
    "upper-armenian", "georgian", "cjk-ideographic", "hiragana", "katakana", "hiragana-iroha",
    "katakana-iroha", "inline", "block", "list-item", "inline-block", "table", "inline-table",
    "table-row-group", "table-header-group", "table-footer-group", "table-row",
    "table-column-group", "table-column", "table-cell", "table-caption", "-webkit-box",
    "-webkit-inline-box", "flex", "-webkit-flex", "inline-flex", "-webkit-inline-flex", "contents",
    "grid", "inline-grid", "flow-root", "auto", "default", "context-menu", "help", "pointer",
    "progress", "wait", "cell", "crosshair", "text", "vertical-text", "alias", "move", "no-drop",
    "not-allowed", "grab", "grabbing", "e-resize", "n-resize", "ne-resize", "nw-resize", "s-resize",
    "se-resize", "sw-resize", "w-resize", "ew-resize", "ns-resize", "nesw-resize", "nwse-resize",
    "col-resize", "row-resize", "all-scroll", "zoom-in", "zoom-out", "-webkit-grab",
    "-webkit-grabbing", "-webkit-zoom-in", "-webkit-zoom-out", "auto-hide", "ltr", "rtl",
    "capitalize", "uppercase", "lowercase", "visible", "collapse", "a3", "a4", "a5", "above",
    "absolute", "always", "avoid", "b4", "b5", "below", "bidi-override", "blink", "both",
    "close-quote", "crop", "cross", "embed", "fixed", "hand", "hide", "higher", "invert",
    "inverted", "isolate-override", "plaintext", "-webkit-isolate", "-webkit-isolate-override",
    "-webkit-plaintext", "landscape", "ledger", "legal", "letter", "level", "line-through", "local",
    "loud", "lower", "mix", "no-close-quote", "no-open-quote", "nowrap", "open-quote", "overline",
    "portrait", "pre", "pre-line", "pre-wrap", "relative", "scroll", "separate", "show", "static",
    "thick", "thin", "underline", "wavy", "ink", "objects", "-webkit-nowrap", "stretch", "start",
    "end", "clone", "slice", "reverse", "horizontal", "vertical", "inline-axis", "block-axis",
    "single", "multiple", "flex-start", "flex-end", "space-between", "space-around", "space-evenly",
    "first-baseline", "last-baseline", "self-start", "self-end", "unsafe", "safe", "legacy", "row",
    "row-reverse", "column", "column-reverse", "wrap-reverse", "forwards", "backwards", "ahead",
    "up", "down", "slow", "fast", "infinite", "slide", "alternate", "read-only", "read-write",
    "read-write-plaintext-only", "element", "ignore", "intrinsic", "min-intrinsic", "min-content",
    "-webkit-min-content", "max-content", "-webkit-max-content", "-webkit-fill-available",
    "fit-content", "-webkit-fit-content", "clip", "ellipsis", "discard", "dot-dash", "dot-dot-dash",
    "wave", "continuous", "skip-white-space", "break-all", "keep-all", "break-word", "break-spaces",
    "space", "loose", "strict", "after-white-space", "anywhere", "checkbox", "radio", "push-button",
    "square-button", "button", "button-bevel", "default-button", "inner-spin-button", "listbox",
    "listitem", "media-controls-background", "media-controls-dark-bar-background",
    "media-controls-fullscreen-background", "media-controls-light-bar-background",
    "media-current-time-display", "media-enter-fullscreen-button", "media-exit-fullscreen-button",
    "media-fullscreen-volume-slider", "media-fullscreen-volume-slider-thumb", "media-mute-button",
    "media-overlay-play-button", "media-play-button", "media-return-to-realtime-button",
    "media-rewind-button", "media-seek-back-button", "media-seek-forward-button", "media-slider",
    "media-sliderthumb", "media-time-remaining-display", "media-toggle-closed-captions-button",
    "media-volume-slider", "media-volume-slider-container", "media-volume-slider-mute-button",
    "media-volume-sliderthumb", "menulist", "menulist-button", "menulist-text",
    "menulist-textfield", "meter", "progress-bar", "progress-bar-value", "slider-horizontal",
    "slider-vertical", "sliderthumb-horizontal", "sliderthumb-vertical", "caret", "searchfield",
    "searchfield-decoration", "searchfield-results-decoration", "searchfield-results-button",
    "searchfield-cancel-button", "snapshotted-plugin-overlay", "textfield",
    "relevancy-level-indicator", "continuous-capacity-level-indicator",
    "discrete-capacity-level-indicator", "rating-level-indicator", "textarea",
    "caps-lock-indicator", "round", "border", "border-box", "content", "content-box", "padding",
    "padding-box", "var", "-internal-variable-value", "env", "avoid-column", "avoid-page", "page",
    "recto", "region", "verso", "margin-box", "stroke-box", "view-box", "contain", "cover",
    "logical", "visual", "lines", "alternate-reverse", "running", "paused", "flat", "preserve-3d",
    "ease", "linear", "ease-in", "ease-out", "ease-in-out", "step-start", "step-end", "jump-start",
    "jump-end", "jump-none", "jump-both", "document", "reset", "visiblePainted", "visibleFill",
    "visibleStroke", "painted", "fill", "stroke", "bounding-box", "spell-out", "digits",
    "literal-punctuation", "no-punctuation", "antialiased", "subpixel-antialiased", "optimizeSpeed",
    "optimizeLegibility", "geometricPrecision", "economy", "exact", "no-limit", "manual", "lr",
    "rl", "tb", "lr-tb", "rl-tb", "tb-rl", "horizontal-tb", "vertical-rl", "vertical-lr",
    "horizontal-bt", "after", "before", "inter-character", "over", "under", "filled", "open", "dot",
    "double-circle", "triangle", "sesame", "ellipse", "closest-side", "closest-corner",
    "farthest-side", "farthest-corner", "sideways", "sideways-right", "upright", "vertical-right",
    "mixed", "font", "glyphs", "inline-box", "initial-letter", "replaced", "on", "off",
    "optimizeQuality", "crisp-edges", "pixelated", "-webkit-crisp-edges",
    "-webkit-optimize-contrast", "nonzero", "evenodd", "at", "break", "wrap", "edges", "alphabetic",
    "sticky", "-webkit-sticky", "coarse", "fine", "hover", "on-demand", "multiply", "screen",
    "overlay", "darken", "lighten", "color-dodge", "color-burn", "hard-light", "soft-light",
    "difference", "exclusion", "hue", "saturation", "color", "luminosity", "isolate", "scale-down",
    "container-scroll", "cross-fade", "image-set", "linear-gradient", "radial-gradient",
    "conic-gradient", "repeating-linear-gradient", "repeating-radial-gradient",
    "repeating-conic-gradient", "-webkit-canvas", "-webkit-cross-fade", "-webkit-gradient",
    "-webkit-linear-gradient", "-webkit-radial-gradient", "-webkit-repeating-linear-gradient",
    "-webkit-repeating-radial-gradient", "-webkit-image-set", "-webkit-named-image", "filter",
    "-webkit-filter", "from", "to", "color-stop", "radial", "attr", "counter", "counters", "rect",
    "polygon", "format", "grayscale", "sepia", "saturate", "hue-rotate", "opacity", "brightness",
    "contrast", "blur", "drop-shadow", "url", "cubic-bezier", "spring", "steps",
    "apple-invert-lightness", "rgb", "rgba", "hsl", "hsla", "matrix", "matrix3d", "perspective",
    "rotate", "rotateX", "rotateY", "rotateZ", "rotate3d", "scale", "scaleX", "scaleY", "scaleZ",
    "scale3d", "skew", "skewX", "skewY", "translate", "translateX", "translateY", "translateZ",
    "translate3d", "fill-box", "path", "calc", "-webkit-calc", "min", "max", "clamp", "from-image",
    "-webkit-paged-x", "-webkit-paged-y", "markers", "span", "minmax", "auto-flow", "dense",
    "balance", "from-dimensions", "from-intrinsic", "weight", "style", "scroll-position",
    "manipulation", "pan-x", "pan-y", "pinch-zoom", "smooth", "allow-end", "first", "force-end",
    "last", "p3", "rec2020", "sRGB", "display-p3", "prefers", "reduce", "no-preference",
    "auto-fill", "auto-fit", "swap", "fallback", "optional", "from-font", "standard", "high",
    "selector", "aliceblue", "antiquewhite", "aquamarine", "azure", "beige", "bisque",
    "blanchedalmond", "blueviolet", "brown", "burlywood", "cadetblue", "chartreuse", "chocolate",
    "coral", "cornflowerblue", "cornsilk", "crimson", "cyan", "darkblue", "darkcyan",
    "darkgoldenrod", "darkgray", "darkgreen", "darkgrey", "darkkhaki", "darkmagenta",
    "darkolivegreen", "darkorange", "darkorchid", "darkred", "darksalmon", "darkseagreen",
    "darkslateblue", "darkslategray", "darkslategrey", "darkturquoise", "darkviolet", "deeppink",
    "deepskyblue", "dimgray", "dimgrey", "dodgerblue", "firebrick", "floralwhite", "forestgreen",
    "gainsboro", "ghostwhite", "gold", "goldenrod", "greenyellow", "honeydew", "hotpink",
    "indianred", "indigo", "ivory", "khaki", "lavender", "lavenderblush", "lawngreen",
    "lemonchiffon", "lightblue", "lightcoral", "lightcyan", "lightgoldenrodyellow", "lightgray",
    "lightgreen", "lightgrey", "lightpink", "lightsalmon", "lightseagreen", "lightskyblue",
    "lightslategray", "lightslategrey", "lightsteelblue", "lightyellow", "limegreen", "linen",
    "magenta", "mediumaquamarine", "mediumblue", "mediumorchid", "mediumpurple", "mediumseagreen",
    "mediumslateblue", "mediumspringgreen", "mediumturquoise", "mediumvioletred", "midnightblue",
    "mintcream", "mistyrose", "moccasin", "navajowhite", "oldlace", "olivedrab", "orangered",
    "orchid", "palegoldenrod", "palegreen", "paleturquoise", "palevioletred", "papayawhip",
    "peachpuff", "peru", "pink", "plum", "powderblue", "rebeccapurple", "rosybrown", "royalblue",
    "saddlebrown", "salmon", "sandybrown", "seagreen", "seashell", "sienna", "skyblue", "slateblue",
    "slategray", "slategrey", "snow", "springgreen", "steelblue", "tan", "thistle", "tomato",
    "turquoise", "violet", "wheat", "whitesmoke", "yellowgreen", "accumulate", "new", "linearRGB",
    "crispedges", "butt", "miter", "bevel", "before-edge", "after-edge", "central",
    "text-before-edge", "text-after-edge", "ideographic", "hanging", "mathematical", "use-script",
    "no-change", "reset-size", "dynamic", "non-scaling-stroke",
};

}  // namespace NKWebKit::CSSAbi
