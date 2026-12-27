#pragma once

#include "prx/libSceNKWebKit/src/CssText.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstdint>
#include <string>
#include <vector>

#define NKWEBKIT_CSS_KEYWORDS(x, t) \
    x(Inherit) x(Initial) x(Unset) x(Revert) x(RevertLayer) x(None) x(Hidden) x(Inset) x(Groove) x(Outset) x(Ridge) \
    x(Dotted) x(Dashed) x(Solid) x(Double) x(Caption) x(Icon) x(Menu) x(MessageBox) x(SmallCaption) \
    x(WebkitMiniControl) x(WebkitSmallControl) x(WebkitControl) x(StatusBar) x(Italic) x(Oblique) x(All) \
    x(SmallCaps) x(CommonLigatures) x(NoCommonLigatures) x(DiscretionaryLigatures) x(NoDiscretionaryLigatures) \
    x(HistoricalLigatures) x(NoHistoricalLigatures) x(Contextual) x(NoContextual) x(AllSmallCaps) x(PetiteCaps) \
    x(AllPetiteCaps) x(Unicase) x(TitlingCaps) x(LiningNums) x(OldstyleNums) x(ProportionalNums) x(TabularNums) \
    x(DiagonalFractions) x(StackedFractions) x(Ordinal) x(SlashedZero) x(HistoricalForms) x(Jis78) x(Jis83) x(Jis90) \
    x(Jis04) x(Simplified) x(Traditional) x(FullWidth) x(ProportionalWidth) x(Ruby) x(Normal) x(Bold) x(Bolder) \
    x(Lighter) x(XxSmall) x(XSmall) x(Small) x(Medium) x(Large) x(XLarge) x(XxLarge) x(WebkitXxxLarge) \
    x(WebkitRubyText) x(Smaller) x(Larger) x(Wider) x(Narrower) x(UltraCondensed) x(ExtraCondensed) x(Condensed) \
    x(SemiCondensed) x(SemiExpanded) x(Expanded) x(ExtraExpanded) x(UltraExpanded) x(Serif) x(SansSerif) x(Cursive) \
    x(Fantasy) x(Monospace) x(WebkitBody) x(WebkitPictograph) x(SystemUi) x(Alpha) x(Aqua) x(Black) x(Blue) \
    x(Fuchsia) x(Gray) x(Green) x(Lime) x(Maroon) x(Navy) x(Olive) x(Orange) x(Purple) x(Red) x(Silver) x(Teal) \
    x(White) x(Yellow) x(Transparent) x(WebkitLink) x(WebkitActivelink) x(Activeborder) x(Activecaption) \
    x(Activetext) x(Appworkspace) x(Background) x(Buttonface) x(Buttonhighlight) x(Buttonshadow) x(Buttontext) \
    x(Activebuttontext) x(Canvas) x(Canvastext) x(Captiontext) x(Field) x(Fieldtext) x(Graytext) x(Highlight) \
    x(Highlighttext) x(Inactiveborder) x(Inactivecaption) x(Inactivecaptiontext) x(Infobackground) x(Infotext) \
    x(Linktext) x(Luminance) x(Menutext) x(Scrollbar) x(Threeddarkshadow) x(Threedface) x(Threedhighlight) \
    x(Threedlightshadow) x(Threedshadow) x(Visitedtext) x(Window) x(Windowframe) x(Windowtext) \
    x(WebkitFocusRingColor) x(Currentcolor) x(Grey) x(WebkitText) x(Repeat) x(RepeatX) x(RepeatY) x(NoRepeat) \
    x(Clear) x(Copy) x(SourceOver) x(SourceIn) x(SourceOut) x(SourceAtop) x(DestinationOver) x(DestinationIn) \
    x(DestinationOut) x(DestinationAtop) x(Xor) x(PlusDarker) x(PlusLighter) x(Baseline) x(Middle) x(Sub) x(Super) \
    x(TextTop) x(TextBottom) x(Top) x(Bottom) x(WebkitBaselineMiddle) x(WebkitAuto) x(Left) x(Right) x(Center) \
    x(Justify) x(WebkitLeft) x(WebkitRight) x(WebkitCenter) x(MatchParent) x(WebkitMatchParent) x(InterWord) \
    x(Distribute) x(InlineStart) x(InlineEnd) x(Outside) x(Inside) x(Disc) x(Circle) x(Square) x(Decimal) \
    x(DecimalLeadingZero) x(ArabicIndic) x(Binary) x(Bengali) x(Cambodian) x(Khmer) x(Devanagari) x(Gujarati) \
    x(Gurmukhi) x(Kannada) x(LowerHexadecimal) x(Lao) x(Malayalam) x(Mongolian) x(Myanmar) x(Octal) x(Oriya) \
    x(Persian) x(Urdu) x(Telugu) x(Tibetan) x(Thai) x(UpperHexadecimal) x(LowerRoman) x(UpperRoman) x(LowerGreek) \
    x(LowerAlpha) x(LowerLatin) x(UpperAlpha) x(UpperLatin) x(Afar) x(EthiopicHalehameAaEt) x(EthiopicHalehameAaEr) \
    x(Amharic) x(EthiopicHalehameAmEt) x(AmharicAbegede) x(EthiopicAbegedeAmEt) x(CjkEarthlyBranch) \
    x(CjkHeavenlyStem) x(Ethiopic) x(EthiopicHalehameGez) x(EthiopicAbegede) x(EthiopicAbegedeGez) \
    x(HangulConsonant) x(Hangul) x(LowerNorwegian) x(Oromo) x(EthiopicHalehameOmEt) x(Sidama) \
    x(EthiopicHalehameSidEt) x(Somali) x(EthiopicHalehameSoEt) x(Tigre) x(EthiopicHalehameTig) x(TigrinyaEr) \
    x(EthiopicHalehameTiEr) x(TigrinyaErAbegede) x(EthiopicAbegedeTiEr) x(TigrinyaEt) x(EthiopicHalehameTiEt) \
    x(TigrinyaEtAbegede) x(EthiopicAbegedeTiEt) x(UpperGreek) x(UpperNorwegian) x(Asterisks) x(Footnotes) x(Hebrew) \
    x(Armenian) x(LowerArmenian) x(UpperArmenian) x(Georgian) x(CjkIdeographic) x(Hiragana) x(Katakana) \
    x(HiraganaIroha) x(KatakanaIroha) x(CjkDecimal) x(Tamil) x(DisclosureOpen) x(DisclosureClosed) \
    x(JapaneseInformal) x(JapaneseFormal) x(KoreanHangulFormal) x(KoreanHanjaInformal) x(KoreanHanjaFormal) \
    x(SimpChineseInformal) x(SimpChineseFormal) x(TradChineseInformal) x(TradChineseFormal) x(EthiopicNumeric) \
    x(Inline) x(Block) x(ListItem) x(InlineBlock) x(Table) x(InlineTable) x(TableRowGroup) x(TableHeaderGroup) \
    x(TableFooterGroup) x(TableRow) x(TableColumnGroup) x(TableColumn) x(TableCell) x(TableCaption) x(WebkitBox) \
    x(WebkitInlineBox) x(Flex) x(InlineFlex) x(Contents) x(Grid) x(InlineGrid) x(FlowRoot) x(Flow) \
    x(WebkitInlineFlex) x(WebkitFlex) x(Auto) x(Default) x(ContextMenu) x(Help) x(Pointer) x(Progress) x(Wait) \
    x(Cell) x(Crosshair) x(Text) x(VerticalText) x(Alias) x(Move) x(NoDrop) x(NotAllowed) x(Grab) x(Grabbing) \
    x(EResize) x(NResize) x(NeResize) x(NwResize) x(SResize) x(SeResize) x(SwResize) x(WResize) x(EwResize) \
    x(NsResize) x(NeswResize) x(NwseResize) x(ColResize) x(RowResize) x(AllScroll) x(ZoomIn) x(ZoomOut) \
    x(WebkitGrab) x(WebkitGrabbing) x(WebkitZoomIn) x(WebkitZoomOut) x(AutoHide) x(Ltr) x(Rtl) x(Capitalize) \
    x(Uppercase) x(Lowercase) x(Visible) x(Collapse) x(A3) x(A4) x(A5) x(Above) x(Absolute) x(Always) x(Avoid) x(B4) \
    x(B5) x(Below) x(BidiOverride) x(Blink) x(Both) x(CloseQuote) x(Crop) x(Cross) x(Embed) x(Fixed) x(Hand) x(Hide) \
    x(Higher) x(Invert) x(Inverted) x(IsolateOverride) x(Plaintext) x(WebkitIsolate) x(WebkitIsolateOverride) \
    x(WebkitPlaintext) x(Landscape) x(Ledger) x(Legal) x(Letter) x(Level) x(LineThrough) x(Local) x(Loud) x(Lower) \
    x(Mix) x(NoCloseQuote) x(NoOpenQuote) x(Nowrap) x(OpenQuote) x(Overline) x(Portrait) x(Pre) x(PreLine) \
    x(PreWrap) x(Relative) x(Scroll) x(Separate) x(Show) x(Static) x(Thick) x(Thin) x(Underline) x(Wavy) x(Ink) \
    x(Objects) x(WebkitNowrap) x(Stretch) x(Start) x(End) x(Clone) x(Slice) x(Reverse) x(Horizontal) x(Vertical) \
    x(InlineAxis) x(BlockAxis) x(Single) x(Multiple) x(FlexStart) x(FlexEnd) x(SpaceBetween) x(SpaceAround) \
    x(SpaceEvenly) x(FirstBaseline) x(LastBaseline) x(SelfStart) x(SelfEnd) x(Unsafe) x(Safe) x(Legacy) x(Row) \
    x(RowReverse) x(Column) x(ColumnReverse) x(WrapReverse) x(Forwards) x(Backwards) x(Ahead) x(Up) x(Down) x(Slow) \
    x(Fast) x(Infinite) x(Slide) x(Alternate) x(ReadOnly) x(ReadWrite) x(ReadWritePlaintextOnly) x(Element) \
    x(Ignore) x(Intrinsic) x(MinIntrinsic) x(MinContent) x(WebkitMinContent) x(MaxContent) x(WebkitMaxContent) \
    x(WebkitFillAvailable) x(FitContent) x(WebkitFitContent) x(Clip) x(Ellipsis) x(Discard) x(DotDash) x(DotDotDash) \
    x(Wave) x(Continuous) x(SkipWhiteSpace) x(BreakAll) x(KeepAll) x(BreakWord) x(BreakSpaces) x(Space) x(Loose) \
    x(Strict) x(AfterWhiteSpace) x(Anywhere) x(Checkbox) x(Radio) x(PushButton) x(SquareButton) x(Button) \
    x(ButtonBevel) x(DefaultButton) x(InnerSpinButton) x(Listbox) x(Listitem) x(MediaControlsBackground) \
    x(MediaControlsDarkBarBackground) x(MediaControlsFullscreenBackground) x(MediaControlsLightBarBackground) \
    x(MediaCurrentTimeDisplay) x(MediaEnterFullscreenButton) x(MediaExitFullscreenButton) \
    x(MediaFullscreenVolumeSlider) x(MediaFullscreenVolumeSliderThumb) x(MediaMuteButton) x(MediaOverlayPlayButton) \
    x(MediaPlayButton) x(MediaReturnToRealtimeButton) x(MediaRewindButton) x(MediaSeekBackButton) \
    x(MediaSeekForwardButton) x(MediaSlider) x(MediaSliderthumb) x(MediaTimeRemainingDisplay) \
    x(MediaToggleClosedCaptionsButton) x(MediaVolumeSlider) x(MediaVolumeSliderContainer) \
    x(MediaVolumeSliderMuteButton) x(MediaVolumeSliderthumb) x(Menulist) x(MenulistButton) x(MenulistText) \
    x(MenulistTextfield) x(Meter) x(ProgressBar) x(ProgressBarValue) x(SliderHorizontal) x(SliderVertical) \
    x(SliderthumbHorizontal) x(SliderthumbVertical) x(Caret) x(Searchfield) x(SearchfieldDecoration) \
    x(SearchfieldResultsDecoration) x(SearchfieldResultsButton) x(SearchfieldCancelButton) x(Textfield) \
    x(RelevancyLevelIndicator) x(ContinuousCapacityLevelIndicator) x(DiscreteCapacityLevelIndicator) \
    x(RatingLevelIndicator) x(Textarea) x(CapsLockIndicator) x(Round) x(Border) x(BorderBox) x(Content) \
    x(ContentBox) x(Padding) x(PaddingBox) x(NoClip) x(Add) x(Subtract) x(Intersect) x(Exclude) x(Var) \
    t(InternalVariableValue, "-internal-variable-value") x(Env) x(AvoidColumn) x(AvoidPage) x(Page) x(Recto) \
    x(Region) x(Verso) x(MarginBox) x(StrokeBox) x(ViewBox) x(Contain) x(Cover) x(Logical) x(Visual) \
    x(AlternateReverse) x(Running) x(Paused) x(Flat) t(Preserve3d, "preserve-3d") x(Ease) x(Linear) x(EaseIn) \
    x(EaseOut) x(EaseInOut) x(StepStart) x(StepEnd) x(JumpStart) x(JumpEnd) x(JumpNone) x(JumpBoth) x(Document) \
    x(Reset) t(VisiblePainted, "visiblePainted") t(VisibleFill, "visibleFill") t(VisibleStroke, "visibleStroke") \
    x(Painted) x(Fill) x(Stroke) x(BoundingBox) x(SpellOut) x(Digits) x(LiteralPunctuation) x(NoPunctuation) \
    x(Antialiased) x(SubpixelAntialiased) t(OptimizeSpeed, "optimizeSpeed") \
    t(OptimizeLegibility, "optimizeLegibility") t(GeometricPrecision, "geometricPrecision") x(Economy) x(Exact) \
    x(NoLimit) x(Manual) x(Lr) x(Rl) x(Tb) x(LrTb) x(RlTb) x(TbRl) x(HorizontalTb) x(VerticalRl) x(VerticalLr) \
    x(HorizontalBt) x(After) x(Before) x(InterCharacter) x(Over) x(Under) x(Filled) x(Open) x(Dot) x(DoubleCircle) \
    x(Triangle) x(Sesame) x(Ellipse) x(ClosestSide) x(ClosestCorner) x(FarthestSide) x(FarthestCorner) x(Sideways) \
    x(SidewaysRight) x(Upright) x(VerticalRight) x(Mixed) x(Font) x(Glyphs) x(InlineBox) x(InitialLetter) \
    x(Replaced) x(On) x(Off) t(OptimizeQuality, "optimizeQuality") x(CrispEdges) x(Pixelated) x(WebkitCrispEdges) \
    x(WebkitOptimizeContrast) x(Nonzero) x(Evenodd) x(At) x(Elements) x(Mandatory) x(Proximity) x(Break) x(Wrap) \
    x(Edges) x(Alphabetic) x(Sticky) x(WebkitSticky) x(Coarse) x(Fine) x(Hover) x(Multiply) x(Screen) x(Overlay) \
    x(Darken) x(Lighten) x(ColorDodge) x(ColorBurn) x(HardLight) x(SoftLight) x(Difference) x(Exclusion) x(Hue) \
    x(Saturation) x(Color) x(Luminosity) x(Isolate) x(ScaleDown) x(ContainerScroll) x(CrossFade) x(ImageSet) \
    x(LinearGradient) x(RadialGradient) x(ConicGradient) x(RepeatingLinearGradient) x(RepeatingRadialGradient) \
    x(RepeatingConicGradient) x(WebkitCanvas) x(WebkitCrossFade) x(WebkitGradient) x(WebkitLinearGradient) \
    x(WebkitRadialGradient) x(WebkitRepeatingLinearGradient) x(WebkitRepeatingRadialGradient) x(WebkitImageSet) \
    x(WebkitNamedImage) x(Filter) x(WebkitFilter) x(From) x(To) x(ColorStop) x(Radial) x(Attr) x(Counter) \
    x(Counters) x(Rect) x(Polygon) x(Format) x(Grayscale) x(Sepia) x(Saturate) x(HueRotate) x(Opacity) x(Brightness) \
    x(Contrast) x(Blur) x(DropShadow) x(Url) x(CubicBezier) x(Spring) x(Steps) \
    t(AppleInvertLightness, "apple-invert-lightness") x(Rgb) x(Rgba) x(Hsl) x(Hsla) x(Hwb) x(Lab) x(Lch) x(Oklab) \
    x(Oklch) x(R) x(G) x(B) x(H) x(S) x(L) x(W) x(A) x(C) x(Matrix) x(Matrix3d) x(Perspective) x(Rotate) \
    t(RotateX, "rotateX") t(RotateY, "rotateY") t(RotateZ, "rotateZ") x(Rotate3d) x(Scale) t(ScaleX, "scaleX") \
    t(ScaleY, "scaleY") t(ScaleZ, "scaleZ") x(Scale3d) x(Skew) t(SkewX, "skewX") t(SkewY, "skewY") x(Translate) \
    t(TranslateX, "translateX") t(TranslateY, "translateY") t(TranslateZ, "translateZ") x(Translate3d) x(FillBox) \
    x(Path) x(Calc) x(WebkitCalc) x(Min) x(Max) x(Clamp) x(Pow) x(Sqrt) x(Hypot) x(Sin) x(Cos) x(E) x(Pi) x(Exp) \
    x(Log) x(Asin) x(Acos) x(Atan) x(Atan2) x(Abs) x(Sign) x(Mod) x(Rem) x(ToZero) x(Nearest) x(Infinity) \
    t(NegativeInfinity, "-infinity") t(NaN, "NaN") x(FromImage) x(WebkitPagedX) x(WebkitPagedY) x(Markers) x(Span) \
    x(Minmax) x(AutoFlow) x(Dense) x(EachLine) x(Balance) x(Weight) x(Style) x(ScrollPosition) x(Manipulation) \
    x(PanX) x(PanY) x(PinchZoom) x(Smooth) x(AllowEnd) x(First) x(ForceEnd) x(Last) x(P3) x(Rec2020) t(SRGB, "sRGB") \
    x(A98Rgb) x(DisplayP3) x(ProphotoRgb) x(SrgbLinear) x(Xyz) x(XyzD50) x(XyzD65) x(ColorContrast) x(Vs) \
    t(AA, "AA") t(AALarge, "AA-large") t(AAA, "AAA") t(AAALarge, "AAA-large") x(ColorMix) x(In) x(Shorter) x(Longer) \
    x(Increasing) x(Decreasing) x(Specified) x(Prefers) x(Reduce) x(NoPreference) x(More) x(Less) x(Light) x(Dark) \
    x(AutoFill) x(AutoFit) x(Swap) x(Fallback) x(Optional) x(FromFont) x(Standard) x(High) x(Cyclic) x(Numeric) \
    x(Symbolic) x(Additive) x(Extends) x(Bullets) x(Numbers) x(Words) x(Selector) x(Compact) x(MatchSource) x(X) \
    x(Y) x(Z) x(Size) x(Layout) x(Paint) x(Ray) x(Sides) x(Aliceblue) x(Antiquewhite) x(Aquamarine) x(Azure) \
    x(Beige) x(Bisque) x(Blanchedalmond) x(Blueviolet) x(Brown) x(Burlywood) x(Cadetblue) x(Chartreuse) x(Chocolate) \
    x(Coral) x(Cornflowerblue) x(Cornsilk) x(Crimson) x(Cyan) x(Darkblue) x(Darkcyan) x(Darkgoldenrod) x(Darkgray) \
    x(Darkgreen) x(Darkgrey) x(Darkkhaki) x(Darkmagenta) x(Darkolivegreen) x(Darkorange) x(Darkorchid) x(Darkred) \
    x(Darksalmon) x(Darkseagreen) x(Darkslateblue) x(Darkslategray) x(Darkslategrey) x(Darkturquoise) x(Darkviolet) \
    x(Deeppink) x(Deepskyblue) x(Dimgray) x(Dimgrey) x(Dodgerblue) x(Firebrick) x(Floralwhite) x(Forestgreen) \
    x(Gainsboro) x(Ghostwhite) x(Gold) x(Goldenrod) x(Greenyellow) x(Honeydew) x(Hotpink) x(Indianred) x(Indigo) \
    x(Ivory) x(Khaki) x(Lavender) x(Lavenderblush) x(Lawngreen) x(Lemonchiffon) x(Lightblue) x(Lightcoral) \
    x(Lightcyan) x(Lightgoldenrodyellow) x(Lightgray) x(Lightgreen) x(Lightgrey) x(Lightpink) x(Lightsalmon) \
    x(Lightseagreen) x(Lightskyblue) x(Lightslategray) x(Lightslategrey) x(Lightsteelblue) x(Lightyellow) \
    x(Limegreen) x(Linen) x(Magenta) x(Mediumaquamarine) x(Mediumblue) x(Mediumorchid) x(Mediumpurple) \
    x(Mediumseagreen) x(Mediumslateblue) x(Mediumspringgreen) x(Mediumturquoise) x(Mediumvioletred) x(Midnightblue) \
    x(Mintcream) x(Mistyrose) x(Moccasin) x(Navajowhite) x(Oldlace) x(Olivedrab) x(Orangered) x(Orchid) \
    x(Palegoldenrod) x(Palegreen) x(Paleturquoise) x(Palevioletred) x(Papayawhip) x(Peachpuff) x(Peru) x(Pink) \
    x(Plum) x(Powderblue) x(Rebeccapurple) x(Rosybrown) x(Royalblue) x(Saddlebrown) x(Salmon) x(Sandybrown) \
    x(Seagreen) x(Seashell) x(Sienna) x(Skyblue) x(Slateblue) x(Slategray) x(Slategrey) x(Snow) x(Springgreen) \
    x(Steelblue) x(Tan) x(Thistle) x(Tomato) x(Turquoise) x(Violet) x(Wheat) x(Whitesmoke) x(Yellowgreen) \
    t(LinearRGB, "linearRGB") x(Crispedges) x(Butt) x(Miter) x(Bevel) x(BeforeEdge) x(AfterEdge) x(Central) \
    x(TextBeforeEdge) x(TextAfterEdge) x(Ideographic) x(Hanging) x(Mathematical) x(UseScript) x(NoChange) \
    x(ResetSize) x(Dynamic) x(NonScalingStroke)

namespace NKWebKit::Css {

#define NKWEBKIT_CSS_NAME(name, ...) name,

enum class Keyword : std::uint16_t { Invalid, NKWEBKIT_CSS_KEYWORDS(NKWEBKIT_CSS_NAME, NKWEBKIT_CSS_NAME) };

#undef NKWEBKIT_CSS_NAME

std::vector<std::string> KeywordNames(WebKitVersion version);
std::uint32_t ProgramKeywordNumber(const TextView& name);

}
