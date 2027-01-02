#include "prx/libSceNKWebKit/src/HtmlFormOwner.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/HtmlTreeDescription.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"

#include <cstddef>
#include <cstdio>
#include <exception>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using namespace std::literals;
using namespace HtmlTreeTest;

struct ParserCase {
    std::u16string_view input;
    std::string_view tree;
};

struct PrefixCase {
    std::u16string_view input;
    std::size_t shortest;
    std::size_t longest;
    std::string_view tree;
};

constexpr ParserCase Cases[] = {
    {u"<!DOCTYPE html><html lang=en><head><meta charset=utf-8><title>Hello &amp; welcome</title><link rel=stylesheet href=a.css></head><body class=\"main page\"><h1>Hi</h1><p>One<p>Two<br>three<img src=x alt=\"a b\"></body></html>\n"sv, "noquirks <!html - -> html[lang=en](head(meta[charset=utf-8] title('Hello & welcome') link[rel=stylesheet href=a.css]) body[class=main\\u0020page](h1('Hi') p('One') p('Two' br 'three' img[src=x alt=a\\u0020b] '\\n')))"},
    {u"<!doctype html>\n<html>\n<head>\n<title>T</title>\n</head>\n<body>\n<ul>\n<li>a\n<li>b\n</ul>\n</body>\n</html>\n<!-- end -->\n"sv, "noquirks <!html - -> html(head('\\n' title('T') '\\n') '\\n' body('\\n' ul('\\n' li('a\\n') li('b\\n')) '\\n\\n\\n' <!-- end --> '\\n'))"},
    {u"<!DOCTYPE html><form action=/a method=post><label for=n>Name</label><input id=n name=n><select name=s><optgroup label=g><option value=1 selected>One<option>Two</optgroup></select><textarea>\n\nx</textarea><button type=submit>Go</button></form>"sv, "noquirks <!html - -> html(head body(form[action=/a method=post](label[for=n]('Name') input[id=n name=n] select[name=s](optgroup[label=g](option[value=1 selected=]('One') option('Two'))) textarea('\\nx') button[type=submit]('Go'))))"},
    {u"<!DOCTYPE html><article><header><h2>A</h2></header><section><p>text <em>em <strong>strong</strong></em></p></section><footer>f</footer></article><aside>x</aside><nav><a href=\"/\">home</a></nav>"sv, "noquirks <!html - -> html(head body(article(header(h2('A')) section(p('text ' em('em ' strong('strong')))) footer('f')) aside('x') nav(a[href=/]('home'))))"},
    {u"<!DOCTYPE html><video controls><source src=a.mp4><track src=t.vtt></video><audio></audio><canvas id=c></canvas><iframe src=x>inner <b>raw</b></iframe>"sv, "noquirks <!html - -> html(head body(video[controls=](source[src=a.mp4] track[src=t.vtt]) audio canvas[id=c] iframe[src=x]('inner <b>raw</b>')))"},
    {u"plain text only"sv, "quirks html(head body('plain text only'))"},
    {u"<p>no doctype</p>"sv, "quirks html(head body(p('no doctype')))"},
    {u"<body><div id=a><div id=b></div></div>"sv, "quirks html(head body(div[id=a](div[id=b])))"},
    {u"<title>only a title</title>"sv, "quirks html(head(title('only a title')) body)"},
    {u"<html><body>x</body></html> trailing text<p>after"sv, "quirks html(head body('x trailing text' p('after')))"},
    {u"<b>1<i>2</b>3</i>4"sv, "quirks html(head body(b('1' i('2')) i('3') '4'))"},
    {u"<p><b><i><u>x</p>y</b>z</u></i>"sv, "quirks html(head body(p(b(i(u('x')))) b(i(u('y'))) i(u('z'))))"},
    {u"<a href=1>one<a href=2>two</a>three</a>"sv, "quirks html(head body(a[href=1]('one') a[href=2]('two') 'three'))"},
    {u"<b><p>x</b>y</p>z"sv, "quirks html(head body(b p(b('x') 'y') 'z'))"},
    {u"<i><b><div>1</i>2</b>3</div>4"sv, "quirks html(head body(i(b) b div(b(i('1') '2') '3') '4'))"},
    {u"<font size=1><font size=1><font size=1><font size=1><p>x</p></font></font></font></font>y"sv, "quirks html(head body(font[size=1](font[size=1](font[size=1](font[size=1](p('x'))))) 'y'))"},
    {u"<b><b><b><b><b><p>x</b></b></b></b></b>y"sv, "quirks html(head body(b(b(b(b(b)) p(b(b(b('x'))) 'y')))))"},
    {u"<a><table><tr><td><a>x</a></table></a>"sv, "quirks html(head body(a(table(tbody(tr(td(a('x'))))))))"},
    {u"<div><p>1<div>2</p>3</div>4"sv, "quirks html(head body(div(p('1') div('2' p '3') '4')))"},
    {u"<h1>a<h2>b</h1>c</h2>"sv, "quirks html(head body(h1('a') h2('b') 'c'))"},
    {u"<nobr>a<nobr>b</nobr>c</nobr>"sv, "quirks html(head body(nobr('a') nobr('b') 'c'))"},
    {u"<b><em><foo><foo><aside></b></em>x"sv, "quirks html(head body(b(em(foo(foo))) em aside(em(b) 'x')))"},
    {u"<p><b><div><marquee></p></b></div>X"sv, "quirks html(head body(p(b) div(b(marquee(p 'X')))))"},
    {u"<b><i><a><s><tt><div></b>1</i>2</a>3</s>4</tt>5</div>"sv, "quirks html(head body(b(i(a(s(tt)))) a(s(tt)) a(s(tt)) s(tt) tt div(tt(s(a(i(b '1') '2') '3') '4') '5')))"},
    {u"<dl><dt>a<dd>b<dt>c</dl>"sv, "quirks html(head body(dl(dt('a') dd('b') dt('c'))))"},
    {u"<ul><li>a<ul><li>b</ul><li>c</ul>"sv, "quirks html(head body(ul(li('a' ul(li('b'))) li('c'))))"},
    {u"<ruby>a<rb>b<rt>c<rtc>d<rp>e</ruby>f"sv, "quirks html(head body(ruby('a' rb('b') rt('c') rtc('d' rp('e'))) 'f'))"},
    {u"<button>a<button>b</button>"sv, "quirks html(head body(button('a') button('b')))"},
    {u"<code><div>x</code>y</div><tt>z<p>q</tt>r"sv, "quirks html(head body(code div(code('x') 'y') tt('z') p(tt('q') 'r')))"},
    {u"<form><form><input></form>x</form><div><form></div></form>"sv, "quirks html(head body(form(input) 'x' div(form)))"},
    {u"<a>1<div>2<div>3</a>4</div>5</div>"sv, "quirks html(head body(a('1') div(a('2') div(a('3') '4') '5')))"},
    {u"<strong><em><u><s><b><i><p>deep</strong>after</p>"sv, "quirks html(head body(strong(em(u(s(b(i))))) s(b(i(p(strong('deep') 'after'))))))"},
    {u"<table><tr><td>1<td>2<tr><td>3</table>"sv, "quirks html(head body(table(tbody(tr(td('1') td('2')) tr(td('3'))))))"},
    {u"<table>text<tr><td>x</table>"sv, "quirks html(head body('text' table(tbody(tr(td('x'))))))"},
    {u"<table><b>x</b><tr><td>y</table>z"sv, "quirks html(head body(b('x') table(tbody(tr(td('y')))) 'z'))"},
    {u"<table><caption>c<tr><td>x</table>"sv, "quirks html(head body(table(caption('c') tbody(tr(td('x'))))))"},
    {u"<table><col><col><colgroup><col><tr><th>h</table>"sv, "quirks html(head body(table(colgroup(col col) colgroup(col) tbody(tr(th('h'))))))"},
    {u"<table><tbody><tr><td><table><tr><td>in</table></table>"sv, "quirks html(head body(table(tbody(tr(td(table(tbody(tr(td('in'))))))))))"},
    {u"<table><tr></tr></tbody></table><tr><td>x"sv, "quirks html(head body(table(tbody(tr)) 'x'))"},
    {u"<table><td><p>a</td><p>b</table>"sv, "quirks html(head body(p('b') table(tbody(tr(td(p('a')))))))"},
    {u"<table><form><input type=hidden><input type=text><tr><td></form></table>"sv, "quirks html(head body(input[type=text] table(form input[type=hidden] tbody(tr(td)))))"},
    {u"<table><select><option>a<tr><td>b</table>"sv, "quirks html(head body(select(option('a')) table(tbody(tr(td('b'))))))"},
    {u"<p><table></table>x"sv, "quirks html(head body(p(table 'x')))"},
    {u"<!doctype html><p><table></table>x"sv, "noquirks <!html - -> html(head body(p table 'x'))"},
    {u"<table> <tr> <td> </td> </tr> </table>"sv, "quirks html(head body(table(' ' tbody(tr(' ' td(' ') ' ') ' '))))"},
    {u"<table><tr><b>a<td>b</b></table>c"sv, "quirks html(head body(b('a') table(tbody(tr(td('b')))) b('c')))"},
    {u"<table><thead><tr><th>a<tfoot><tr><td>b<tbody><tr><td>c</table>"sv, "quirks html(head body(table(thead(tr(th('a'))) tfoot(tr(td('b'))) tbody(tr(td('c'))))))"},
    {u"<table><svg><tr><td>x</svg></table>"sv, "quirks html(head body(svg svg(svg tr(svg td('x'))) table))"},
    {u"<table><!--c--><tr><!--d--><td><!--e--></table>"sv, "quirks html(head body(table(<!--c--> tbody(tr(<!--d--> td(<!--e-->))))))"},
    {u"<table><style>a{}</style><script>b</script><tr></table>"sv, "quirks html(head body(table(style('a{}') script('b') tbody(tr))))"},
    {u"<table><tr><td></body></html><td>x</table>y"sv, "quirks html(head body(table(tbody(tr(td td('x')))) 'y'))"},
    {u"<table><a>1<tr><td>2</a>3</table>4"sv, "quirks html(head body(a('1') table(tbody(tr(td('23')))) a('4')))"},
    {u"<div"sv, "quirks html(head body)"},
    {u"<div class"sv, "quirks html(head body)"},
    {u"<div class=\"a"sv, "quirks html(head body)"},
    {u"<div class=a"sv, "quirks html(head body)"},
    {u"</"sv, "quirks html(head body('</'))"},
    {u"<"sv, "quirks html(head body('<'))"},
    {u"<!"sv, "quirks <!----> html(head body)"},
    {u"<p title=x>a"sv, "quirks html(head body(p[title=x]('a')))"},
    {u"<a href=\"x>y\">z"sv, "quirks html(head body(a[href=x>y]('z')))"},
    {u"<title>never closed <b>x"sv, "quirks html(head(title('never closed <b>x')) body)"},
    {u"<textarea>a</b>"sv, "quirks html(head body(textarea('a</b>')))"},
    {u"<select><option>a"sv, "quirks html(head body(select(option('a'))))"},
    {u"<div><span><b>"sv, "quirks html(head body(div(span(b))))"},
    {u"<p></p"sv, "quirks html(head body(p))"},
    {u"<!--unclosed"sv, "quirks <!--unclosed--> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"x"sv, "quirks <!html x -> html(head body)"},
    {u"<style>a{"sv, "quirks html(head(style('a{')) body)"},
    {u"<script>a"sv, "quirks html(head(script('a')) body)"},
    {u"<![CDATA[x"sv, "quirks <!--[CDATA[x--> html(head body)"},
    {u"<!D"sv, "noquirks "},
    {u"<!D>x"sv, "noquirks "},
    {u"<!D>text<p>y"sv, "quirks <!--D--> html(head body('text' p('y')))"},
    {u"a<!DOC"sv, "quirks html(head body('a'))"},
    {u"<!DOCTYPE html pub"sv, "noquirks "},
    {u"<svg><![CD"sv, "quirks html(head body(svg svg))"},
    {u"<svg><path d=\"M0"sv, "quirks html(head body(svg svg))"},
    {u"&amp;&lt;&gt;&quot;&nbsp;&copy;"sv, "quirks html(head body('&<>\"\\u00a0\\u00a9'))"},
    {u"&amp &lt &gt"sv, "quirks html(head body('& < >'))"},
    {u"&notit; &notin; &not"sv, "quirks html(head body('\\u00acit; \\u2209 \\u00ac'))"},
    {u"&#65;&#x41;&#x1F600;&#0;&#x80;&#x9f;&#xD800;&#x110000;"sv, "quirks html(head body('AA\\ud83d\\ude00\\ufffd\\u20ac\\u0178\\ufffd\\ufffd'))"},
    {u"&unknown; &;&#;&#x;"sv, "quirks html(head body('&unknown; &;&#;&#x;'))"},
    {u"<a href=\"?a=1&copy=2&amp=3&lt4\">"sv, "quirks html(head body(a[href=?a=1&copy=2&amp=3&lt4]))"},
    {u"<a title=\"&notit;&not;&not=\">"sv, "quirks html(head body(a[title=&notit;\\u00ac&not=]))"},
    {u"&NotEqualTilde;&fjlig;&acE;&CounterClockwiseContourIntegral;"sv, "quirks html(head body('\\u2242\\u0338fj\\u223e\\u0333\\u2233'))"},
    {u"&#13;&#10;x"sv, "quirks html(head body('x'))"},
    {u"&"sv, "quirks html(head body('&'))"},
    {u"x&"sv, "quirks html(head body('x&'))"},
    {u"&ampx &AMP; &Amp;"sv, "quirks html(head body('&x & &Amp;'))"},
    {u"<p title=\"&#x26;amp;\">&#38;lt;"sv, "quirks html(head body(p[title=&amp;]('&lt;')))"},
    {u"<!-- a --><p>b<!-- c --></p><!--d-->"sv, "quirks <!-- a --> html(head body(p('b' <!-- c -->) <!--d-->))"},
    {u"<!----><!---><!--->x"sv, "quirks <!----> <!----> <!----> html(head body('x'))"},
    {u"<!-- a -- b --!>c-->"sv, "quirks <!-- a -- b --> html(head body('c-->'))"},
    {u"<!-->x-->"sv, "quirks <!----> html(head body('x-->'))"},
    {u"<!-a>b"sv, "quirks <!---a--> html(head body('b'))"},
    {u"<?xml version=\"1.0\"?>x"sv, "quirks <!--?xml version=\"1.0\"?--> html(head body('x'))"},
    {u"</ foo>x"sv, "quirks <!-- foo--> html(head body('x'))"},
    {u"<!x><p>"sv, "quirks <!--x--> html(head body(p))"},
    {u"<html><!--1--><head><!--2--></head><!--3--><body><!--4--></body><!--5--></html><!--6-->"sv, "quirks html(<!--1--> head(<!--2-->) <!--3--> body(<!--4-->) <!--5-->) <!--6-->"},
    {u"<!--a--b---c-->d"sv, "quirks <!--a--b---c--> html(head body('d'))"},
    {u"<!-- <!-- nested --> -->"sv, "quirks <!-- <!-- nested --> html(head body('-->'))"},
    {u"<!DOCTYPE html>"sv, "noquirks <!html - -> html(head body)"},
    {u"<!doctype HTML PUBLIC \"-//W3C//DTD HTML 4.01//EN\" \"http://www.w3.org/TR/html4/strict.dtd\"><p><table>"sv, "noquirks <!html -//W3C//DTD HTML 4.01//EN http://www.w3.org/TR/html4/strict.dtd> html(head body(p table))"},
    {u"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01 Transitional//EN\"><p><table>"sv, "quirks <!html -//W3C//DTD HTML 4.01 Transitional//EN -> html(head body(p(table)))"},
    {u"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01 Transitional//EN\" \"http://www.w3.org/TR/html4/loose.dtd\"><p><table>"sv, "limited <!html -//W3C//DTD HTML 4.01 Transitional//EN http://www.w3.org/TR/html4/loose.dtd> html(head body(p table))"},
    {u"<!DOCTYPE html SYSTEM \"about:legacy-compat\">x"sv, "noquirks <!html - about:legacy-compat> html(head body('x'))"},
    {u"<!DOCTYPE foo>x"sv, "quirks <!foo - -> html(head body('x'))"},
    {u"<!DOCTYPE>x"sv, "quirks <!- - -> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.0 Strict//EN\" \"http://www.w3.org/TR/xhtml1/DTD/xhtml1-strict.dtd\">x"sv, "noquirks <!html -//W3C//DTD XHTML 1.0 Strict//EN http://www.w3.org/TR/xhtml1/DTD/xhtml1-strict.dtd> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.0 Transitional//EN\" \"x\">x"sv, "limited <!html -//W3C//DTD XHTML 1.0 Transitional//EN x> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC \"-//IETF//DTD HTML 2.0//EN\">x"sv, "quirks <!html -//IETF//DTD HTML 2.0//EN -> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC 'a' 'b' c>x"sv, "noquirks <!html a b> html(head body('x'))"},
    {u"<p><!DOCTYPE html>x"sv, "quirks html(head body(p('x')))"},
    {u"<!DOCTYPE html bogus>x"sv, "quirks <!html - -> html(head body('x'))"},
    {u"<!DOCTYPEhtml>x"sv, "noquirks <!html - -> html(head body('x'))"},
    {u"<!DOCTYPE html SYSTEM \"http://www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd\">x"sv, "quirks <!html - http://www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd> html(head body('x'))"},
    {u"<!DOCTYPE HTML PUBLIC \"html\">x"sv, "quirks <!html html -> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC \"-/\017W3C//DTD HTML 3\0162//EN\">x"sv, "quirks <!html -/\\u000fW3C//DTD HTML 3\\u000e2//EN -> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1\0160 Transitional//EN\" \"x\">x"sv, "limited <!html -//W3C//DTD XHTML 1\\u000e0 Transitional//EN x> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC \"-/W3C\017DTD HTML 4.0 Transitional/EN\">x"sv, "quirks <!html -/W3C\\u000fDTD HTML 4.0 Transitional/EN -> html(head body('x'))"},
    {u"<!DOCTYPE html SYSTEM \"http:/\017www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd\">x"sv, "quirks <!html - http:/\\u000fwww.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC \"-//W3C//DTD HTML 3\u01622//EN\">x"sv, "noquirks <!html -//W3C//DTD HTML 3\\u01622//EN -> html(head body('x'))"},
    {u"<script>if (a<b) { x(\"</div>\"); }</script>y"sv, "quirks html(head(script('if (a<b) { x(\"</div>\"); }')) body('y'))"},
    {u"<script><!--<script></script>--></script>x"sv, "quirks html(head(script('<!--<script></script>-->')) body('x'))"},
    {u"<script><!--x</script>y"sv, "quirks html(head(script('<!--x')) body('y'))"},
    {u"<style>a > b { content: \"</p>\" }</style>x"sv, "quirks html(head(style('a > b { content: \"</p>\" }')) body('x'))"},
    {u"<head><script src=a></script><style></style></head>x"sv, "quirks html(head(script[src=a] style) body('x'))"},
    {u"<script type=\"text/plain\">&amp;<b></script>&amp;"sv, "quirks html(head(script[type=text/plain]('&amp;<b>')) body('&'))"},
    {u"<style><!--</style>--></style>x"sv, "quirks html(head(style('<!--')) body('-->x'))"},
    {u"<noscript><p>a</p></noscript>b"sv, "quirks html(head(noscript) body(p('a') 'b'))"},
    {u"<head><noscript><link rel=x><p>y</noscript>z"sv, "quirks html(head(noscript(link[rel=x])) body(p('yz')))"},
    {u"<xmp><b>x</xmp>y"sv, "quirks html(head body(xmp('<b>x') 'y'))"},
    {u"<noembed><b></noembed><noframes><i></noframes>z"sv, "quirks html(head body(noembed('<b>') noframes('<i>') 'z'))"},
    {u"<plaintext><b>x</plaintext>y"sv, "quirks html(head body(plaintext('<b>x</plaintext>y')))"},
    {u"<script></script ><p>a</SCRIPT>b"sv, "quirks html(head(script) body(p('ab')))"},
    {u"<svg><script>a<b></b></script></svg>c"sv, "quirks html(head body(svg svg(svg script('a')) b 'c'))"},
    {u"<svg viewbox=\"0 0 1 1\"><foreignobject><p>x</foreignobject><lineargradient gradientunits=u></svg>y"sv, "quirks html(head body(svg svg[viewBox=0\\u00200\\u00201\\u00201](svg foreignObject(p('x' lineargradient[gradientunits=u]('y'))))))"},
    {u"<math definitionurl=a><mi>x<b>y</mi><mo><mglyph></math>"sv, "quirks html(head body(math math[definitionURL=a](math mi('x' b('y' mo(mglyph))))))"},
    {u"<svg xlink:href=a xml:lang=b xmlns:xlink=c xmlns=d xlink:foo=e><use xlink:href=\"#a\"/></svg>"sv, "quirks html(head body(svg svg[xlink:href=a xml:lang=b xmlns:xlink=c xmlns=d xlink:foo=e](svg use[xlink:href=#a])))"},
    {u"<svg><desc><b>a</desc><title><i>b</title><p>c"sv, "quirks html(head body(svg svg(svg desc(b('a' title('<i>b') p('c'))))))"},
    {u"<svg><![CDATA[a<b>]]></svg><![CDATA[c]]>"sv, "quirks html(head body(svg svg('a<b>') <!--[CDATA[c]]-->))"},
    {u"<math><annotation-xml encoding=\"text/html\"><p>x</annotation-xml><annotation-xml><p>y"sv, "quirks html(head body(math math(math annotation-xml[encoding=text/html](p('x' annotation-xml) p('y')))))"},
    {u"<svg/>x<svg><g/><g>y</svg>"sv, "quirks html(head body(svg svg 'x' svg svg(svg g svg g('y'))))"},
    {u"<svg><font color=a>x</svg><svg><font>y</svg>"sv, "quirks html(head body(svg svg font[color=a]('x' svg svg(svg font('y')))))"},
    {u"<math><mi><svg><mi>"sv, "quirks html(head body(math math(math mi(svg svg(svg mi)))))"},
    {u"<svg><a><b>x"sv, "quirks html(head body(svg svg(svg a) b('x')))"},
    {u"<template><p>a</p></template>b"sv, "quirks html(head(template({p('a')})) body('b'))"},
    {u"<template><tr><td>x</template>"sv, "quirks html(head(template({tr(td('x'))})) body)"},
    {u"<table><template><td>x</template><tr><td>y</table>"sv, "quirks html(head body(table(template({td('x')}) tbody(tr(td('y'))))))"},
    {u"<template><template>a</template>b"sv, "quirks html(head(template({template({'a'}) 'b'})) body)"},
    {u"<head><template>x</template></head>y"sv, "quirks html(head(template({'x'})) body('y'))"},
    {u"<template><col><tr>"sv, "quirks html(head(template({col})) body)"},
    {u"<div><template></div>x"sv, "quirks html(head body(div(template({'x'}))))"},
    {u"<select><template><option>a</template></select>"sv, "quirks html(head body(select(template({option('a')}))))"},
    {u"<template><script>a</script><style>b</style></template>"sv, "quirks html(head(template({script('a') style('b')})) body)"},
    {u"<template><form><form><input></form></template><form>"sv, "quirks html(head(template({form(form(input))})) body(form))"},
    {u"<frameset><frame><frameset><frame></frameset><noframes>x<b></noframes></frameset>"sv, "quirks html(head frameset(frame frameset(frame) noframes('x<b>')))"},
    {u"<p>a<frameset><frame>"sv, "quirks html(head body(p('a')))"},
    {u"<body><frameset>"sv, "quirks html(head body)"},
    {u"<frameset></frameset> x <!--c--></html> y <!--d-->"sv, "quirks html(head frameset '  ' <!--c--> '  ') <!--d-->"},
    {u"<html><frameset cols=1> a b </frameset>"sv, "quirks html(head frameset[cols=1]('   '))"},
    {u"<div> <frameset><frame>"sv, "quirks html(head frameset(frame))"},
    {u"<select><option>a<option>b<optgroup><option>c<optgroup>d</select>"sv, "quirks html(head body(select(option('a') option('b') optgroup(option('c')) optgroup('d'))))"},
    {u"<select><input>x"sv, "quirks html(head body(select input 'x'))"},
    {u"<select><b>a<table><tr><td>x</select>"sv, "quirks html(head body(select('ax')))"},
    {u"<select><select>x"sv, "quirks html(head body(select 'x'))"},
    {u"<select><script>a</script><p>b</p>"sv, "quirks html(head body(select(script('a') 'b')))"},
    {u"<table><tr><td><select><option>a<td>b"sv, "quirks html(head body(table(tbody(tr(td(select(option('a'))) td('b'))))))"},
    {u"<select><textarea>a</textarea></select>"sv, "quirks html(head body(select textarea('a')))"},
    {u"<select><option>a<hr><option>b</select>"sv, "quirks html(head body(select(option('a') option('b'))))"},
    {u"a\x0""b"sv, "quirks html(head body('ab'))"},
    {u"<p\x0>x"sv, "quirks html(head body(p\\ufffd('x')))"},
    {u"<a b=\x0""c\x0>"sv, "quirks html(head body(a[b=\\ufffdc\\ufffd]))"},
    {u"<!--a\x0""b-->"sv, "quirks <!--a\\ufffdb--> html(head body)"},
    {u"<svg>a\x0""b"sv, "quirks html(head body(svg svg('a\\ufffdb')))"},
    {u"<script>a\x0""b</script>"sv, "quirks html(head(script('a\\ufffdb')) body)"},
    {u"<select>a\x0""b"sv, "quirks html(head body(select('ab')))"},
    {u"<table>a\x0""b"sv, "quirks html(head body('ab' table))"},
    {u"<title>a\x0""b</title>"sv, "quirks html(head(title('a\\ufffdb')) body)"},
    {u"\x0"sv, "quirks html(head body)"},
    {u"<\x0"sv, "quirks html(head body('<\\ufffd'))"},
    {u"&\x0"sv, "quirks html(head body('&'))"},
    {u"a\r\nb\rc\n\rd"sv, "quirks html(head body('a\\nb\\nc\\n\\nd'))"},
    {u"<pre>\n\nx</pre><pre>\r\ny</pre><textarea>\nz</textarea><listing>\n\nq</listing>"sv, "quirks html(head body(pre('\\nx') pre('y') textarea('z') listing('\\nq')))"},
    {u"<a b=\"x\r\ny\">"sv, "quirks html(head body(a[b=x\\ny]))"},
    {u"<pre>\n<b>\nx"sv, "quirks html(head body(pre(b('\\nx'))))"},
    {u"\r\n\r\n<p>"sv, "quirks html(head body(p))"},
    {u"<p a=1 A=2 b>x"sv, "quirks html(head body(p[a=1 b=]('x')))"},
    {u"<p a = \"1\" b='2' c=3/>x"sv, "quirks html(head body(p[a=1 b=2 c=3/]('x')))"},
    {u"<p =a \"b\" 'c>x"sv, "quirks html(head body(p[=a= \"b\"= 'c=]('x')))"},
    {u"<p a=b=c d`e=f<g>"sv, "quirks html(head body(p[a=b=c d`e=f<g]))"},
    {u"<p/a/b/c>x"sv, "quirks html(head body(p[a= b= c=]('x')))"},
    {u"<br/><br /><div/>x"sv, "quirks html(head body(br br div('x')))"},
    {u"<p a=\"1\"b=\"2\">"sv, "quirks html(head body(p[a=1 b=2]))"},
    {u"<html a=1><html b=2 a=3><body c=4><body d=5 c=6>"sv, "quirks html[a=1 b=2](head body[c=4 d=5])"},
    {u"</p a=1 b>x"sv, "quirks html(head body('x'))"},
    {u"<IMG SRC=X onError=\"y\">"sv, "quirks html(head body(img[src=X onerror=y]))"},
    {u"<p id=\"caf\u00e9\" \u00e9=\u4e2d>\u4e2d\u6587 \U0001f600"sv, "quirks html(head body(p[id=caf\\u00e9 \\u00e9=\\u4e2d]('\\u4e2d\\u6587 \\ud83d\\ude00')))"},
    {u""sv, "quirks html(head body)"},
    {u"   "sv, "quirks html(head body)"},
    {u"\n"sv, "quirks html(head body)"},
    {u"\ufeffx"sv, "quirks html(head body('\\ufeffx'))"},
    {u"<image src=x>"sv, "quirks html(head body(img[src=x]))"},
    {u"<isindex prompt=a>"sv, "quirks html(head body(isindex[prompt=a]))"},
    {u"<keygen name=a>"sv, "quirks html(head body(keygen[name=a]))"},
    {u"<menuitem>a</menuitem>b"sv, "quirks html(head body(menuitem('a') 'b'))"},
    {u"<dialog open>a<p>b</dialog>c"sv, "quirks html(head body(dialog[open=]('a' p('b')) 'c'))"},
    {u"<search><p>a</search>b"sv, "quirks html(head body(search(p('ab'))))"},
    {u"<main>a<main>b"sv, "quirks html(head body(main('a' main('b'))))"},
    {u"<applet><param name=a></applet>b"sv, "quirks html(head body(applet(param[name=a]) 'b'))"},
    {u"<object><embed src=x><p>a</object>b"sv, "quirks html(head body(object(embed[src=x] p('a')) 'b'))"},
    {u"<marquee>a</b></marquee>"sv, "quirks html(head body(marquee('a')))"},
    {u"</br></p></b>"sv, "quirks html(head body(br p))"},
    {u"<hr><wbr><area><base><bgsound>"sv, "quirks html(head body(hr wbr area base bgsound))"},
    {u"<head></head><title>late</title>x<title>in body</title>"sv, "quirks html(head(title('late')) body('x' title('in body')))"},
    {u"<foo-bar baz>custom</foo-bar><unknown>x"sv, "quirks html(head body(foo-bar[baz=]('custom') unknown('x')))"},
    {u"<details><summary>a</summary>b</details>"sv, "quirks html(head body(details(summary('a') 'b')))"},
    {u"<picture><source><img></picture>"sv, "quirks html(head body(picture(source img)))"},
    {u"<rp>a<rt>b"sv, "quirks html(head body(rp('a' rt('b'))))"},
    {u"<center><listing>a</center>b"sv, "quirks html(head body(center(listing('a')) 'b'))"},
    {u"<head><head><body><head>x"sv, "quirks html(head body('x'))"},
    {u"<html><head></html>x"sv, "quirks html(head body('x'))"},
    {u"</html></head><p>"sv, "quirks html(head body(p))"},
    {u"<b><i><div></b></div>x"sv, "quirks html(head body(b(i) i(div(b) 'x')))"},
    {u"<b><i><p>1</b>2</p>3"sv, "quirks html(head body(b(i) i(p(b('1') '2') '3')))"},
    {u"<b><i><u><div>1</b>2</div>3"sv, "quirks html(head body(b(i(u)) i(u(div(b('1') '2') '3'))))"},
    {u"<b><i><div><p></b></i>x</p></div>y"sv, "quirks html(head body(b(i) i div(i(b) p(i(b) 'x')) 'y'))"},
    {u"<b><i><em><s><u><div>1</b></div>2"sv, "quirks html(head body(b(i(em(s(u)))) em(s(u(div(b('1')) '2')))))"},
    {u"<template>a<b>c</template>"sv, "quirks html(head(template({'a' b('c')})) body)"},
    {u"<template>a<table>b</table></template>"sv, "quirks html(head(template({'ab' table})) body)"},
    {u"<math><annotation-xml encoding=x><b>1"sv, "quirks html(head body(math math(math annotation-xml[encoding=x]) b('1')))"},
    {u"<math><annotation-xml encoding=\"TEXT/HTML\"><b>1"sv, "quirks html(head body(math math(math annotation-xml[encoding=TEXT/HTML](b('1')))))"},
    {u"<math><annotation-xml encoding=application/xhtml+xml><b>1"sv, "quirks html(head body(math math(math annotation-xml[encoding=application/xhtml+xml](b('1')))))"},
    {u"<math><annotation-xml encoding='text&#15;html'><b>1"sv, "quirks html(head body(math math(math annotation-xml[encoding=text\\u000fhtml](b('1')))))"},
    {u"<math><annotation-xml encoding='application&#15;xhtml&#11;xml'><b>1"sv, "quirks html(head body(math math(math annotation-xml[encoding=application\\u000fxhtml\\u000bxml](b('1')))))"},
    {u"<math><annotation-xml encoding='text&#303;html'><b>1"sv, "quirks html(head body(math math(math annotation-xml[encoding=text\\u012fhtml]) b('1')))"},
    {u"<math><annotation-xml><b>1"sv, "quirks html(head body(math math(math annotation-xml) b('1')))"},
    {u"<!DOCTYPE html PUBLIC>x"sv, "quirks <!html - -> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC 'a'>x"sv, "noquirks <!html a -> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC\x9\"a\">x"sv, "noquirks <!html a -> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC\"-//W3C//DTD HTML 4.01//EN\">x"sv, "noquirks <!html -//W3C//DTD HTML 4.01//EN -> html(head body('x'))"},
    {u"<table>\xb""1"sv, "quirks html(head body('\\u000b1' table))"},
    {u"\xb<html>1"sv, "quirks html(head body('\\u000b1'))"},
    {u"<p><b><applet>1</b>2</applet>3"sv, "quirks html(head body(p(b(applet('12') '3'))))"},
    {u"<applet><i>1</applet>2"sv, "quirks html(head body(applet(i('1')) '2'))"},
    {u"<svg><g/>1<b/>2"sv, "quirks html(head body(svg svg(svg g '1') b('2')))"},
    {u"<svg><a/><math/>1"sv, "quirks html(head body(svg svg(svg a svg math '1')))"},
    {u"<table><svg/>1"sv, "quirks html(head body(svg svg '1' table))"},
    {u"<br/>1<div/>2"sv, "quirks html(head body(br '1' div('2')))"},
    {u"<a><div><div><div><div><div><div><div><div><div>x<a>y"sv, "quirks html(head body(a div(a div(a div(a div(a div(a div(a div(a div(a(div('x' a('y')))))))))))))"},
    {u"<p><i>a</p><nobr>c"sv, "quirks html(head body(p(i('a')) i(nobr('c'))))"},
    {u"<p><b>a</p><xmp>b"sv, "quirks html(head body(p(b('a')) b(xmp('b'))))"},
    {u"<script><!--x<!y<p>z</script>w"sv, "quirks html(head(script('<!--x<!y<p>z')) body('w'))"},
    {u"<select><optgroup><option>a</optgroup>b"sv, "quirks html(head body(select(optgroup(option('a')) 'b')))"},
    {u"<div><b>a</div><input>b"sv, "quirks html(head body(div(b('a')) b(input 'b')))"},
    {u"<p>a<math><mo><p>x"sv, "quirks html(head body(p('a' math math(math mo(p('x'))))))"},
    {u"<table><tfoot><svg></table>x"sv, "quirks html(head body(svg svg table(tfoot) 'x'))"},
    {u"<template><form>a<form>b</form>c</form>d</template>e"sv, "quirks html(head(template({form('a' form('b')) 'c' 'd'})) body('e'))"},
    {u"<form>a</form>b<form>c</form>d"sv, "quirks html(head body(form('a') 'b' form('c') 'd'))"},
    {u"<head><noscript><head><link></noscript>x"sv, "quirks html(head(noscript link) body('x'))"},
    {u"<head><noscript><link><head><p>x"sv, "quirks html(head(noscript(link)) body(p('x')))"},
    {u"<p>a<command>b"sv, "quirks html(head body(p('a' command 'b')))"},
    {u"<head><command><title>x"sv, "quirks html(head(command title('x')) body)"},
    {u"<select><command>x"sv, "quirks html(head body(select('x')))"},
    {u"<table><command>x"sv, "quirks html(head body(command 'x' table))"},
    {u"a<command/>b"sv, "quirks html(head body('a' command 'b'))"},
    {u"<svg><command>x</command>y"sv, "quirks html(head body(svg svg(svg command('x') 'y')))"},
    {u"</command>x"sv, "quirks html(head body('x'))"},
    {u"<head><noscript><command>x"sv, "quirks html(head(noscript command) body('x'))"},
    {u"<frameset><command>"sv, "quirks html(head frameset)"},
    {u"<template><command>x"sv, "quirks html(head(template({command 'x'})) body)"},
    {u"<command></command>x"sv, "quirks html(head(command) body('x'))"},
    {u"<command type=a a=b><b>x"sv, "quirks html(head(command[type=a a=b]) body(b('x')))"},
    {u"<math><mi><command>x"sv, "quirks html(head body(math math(math mi(command 'x'))))"},
    {u"<table><tr><td><command>x</td>"sv, "quirks html(head body(table(tbody(tr(td(command 'x'))))))"},
    {u"<b><command>x</b>y"sv, "quirks html(head body(b(command 'x') 'y'))"},
    {u"<head></head><command>x"sv, "quirks html(head body(command 'x'))"},
    {u"<body></body><command>x"sv, "quirks html(head body(command 'x'))"},
    {u"<table><caption><command>x"sv, "quirks html(head body(table(caption(command 'x'))))"},
    {u"<table><colgroup><command>x"sv, "quirks html(head body(command 'x' table(colgroup)))"},
    {u"<ul><li><command><li>x"sv, "quirks html(head body(ul(li(command) li('x'))))"},
    {u"<svg><desc><command>x"sv, "quirks html(head body(svg svg(svg desc(command 'x'))))"},
    {u"<p><layer>a<p>b</layer>c"sv, "quirks html(head body(p(layer('a')) p('bc')))"},
    {u"<nolayer>a<p>b</nolayer>c"sv, "quirks html(head body(nolayer('a' p('bc'))))"},
    {u"<b><layer>a</b>b"sv, "quirks html(head body(b(layer('a')) 'b'))"},
    {u"<table><layer>a"sv, "quirks html(head body(layer('a') table))"},
    {u"<select><layer>a"sv, "quirks html(head body(select('a')))"},
    {u"<a><b><div><div><div><div><div><div><div><div></a></div>x<i>y"sv, "quirks html(head body(a(b) b(div(a div(a div(a div(a div(a div(a div(a div(a) a('x' i('y'))))))))))))"},
    {u"<a><b><div><div><div><div><div><div><div><div></a></div></div></div>x<i>y"sv, "quirks html(head body(a(b) b(div(a div(a div(a div(a div(a div(a div(a div(a))) a('x' i('y'))))))))))"},
    {u"<a><b><div><div><div><div><div><div><div><div></a></div></div></div></div></div></div>x<i>y"sv, "quirks html(head body(a(b) b(div(a div(a div(a div(a div(a div(a div(a div(a)))))) a('x' i('y')))))))"},
    {u"<template><form><p></form>a<form></form>b"sv, "quirks html(head(template({form(p) 'a' form 'b'})) body)"},
    {u"<form><template></form>a"sv, "quirks html(head body(form(template({'a'}))))"},
    {u"<form><div><form></form>a</form>b"sv, "quirks html(head body(form(div('ab'))))"},
    {u"<form><p></form>x</form>y"sv, "quirks html(head body(form(p) 'xy'))"},
    {u"<template><form><form></form></form>x"sv, "quirks html(head(template({form(form) 'x'})) body)"},
    {u"<template></form>x"sv, "quirks html(head(template({'x'})) body)"},
    {u"<form><table><form></form></form>x"sv, "quirks html(head body(form('x' table)))"},
    {u"<template><form><b></form>x"sv, "quirks html(head(template({form(b) b('x')})) body)"},
    {u"<form><b></form>x"sv, "quirks html(head body(form(b('x'))))"},
    {u"<template><form><div><form></form></div></form>x"sv, "quirks html(head(template({form(div(form)) 'x'})) body)"},
    {u"<svg><g></p>x"sv, "quirks html(head body(svg svg(svg g(p 'x'))))"},
    {u"<svg></br>x"sv, "quirks html(head body(svg svg(br 'x')))"},
    {u"<math><mi></p>x"sv, "quirks html(head body(math math(math mi(p 'x'))))"},
    {u"<svg><desc></p>x"sv, "quirks html(head body(svg svg(svg desc(p 'x'))))"},
    {u"<math></p></br>x"sv, "quirks html(head body(math math(p br 'x')))"},
    {u"<p><svg></p>x"sv, "quirks html(head body(p(svg svg) 'x'))"},
    {u"<svg><p></p></g>x"sv, "quirks html(head body(svg svg p 'x'))"},
    {u"<svg><![CDATA[a]]]>b"sv, "quirks html(head body(svg svg('a]]]>b')))"},
    {u"<svg><![CDATA[a]]]]>b"sv, "quirks html(head body(svg svg('a]]b')))"},
    {u"<svg><![CDATA[]]]]]>b]]>c"sv, "quirks html(head body(svg svg(']]]]]>bc')))"},
    {u"<svg><![CDATA[a] ]]>b"sv, "quirks html(head body(svg svg('a] b')))"},
    {u"<svg xml:base=a xml:lang=b xml:space=c contentscripttype=d contentstyletype=e externalresourcesrequired=f>"sv, "quirks html(head body(svg svg[xml:base=a xml:lang=b xml:space=c contentScriptType=d contentStyleType=e externalResourcesRequired=f]))"},
    {u"<math xml:base=a definitionurl=b contentscripttype=c>"sv, "quirks html(head body(math math[xml:base=a definitionURL=b contentscripttype=c]))"},
    {u"<p xml:base=a viewbox=1>"sv, "quirks html(head body(p[xml:base=a viewbox=1]))"},
    {u"<select><hr>a"sv, "quirks html(head body(select('a')))"},
    {u"<select><optgroup><option>a<hr>b"sv, "quirks html(head body(select(optgroup(option('ab')))))"},
    {u"<select><option>a<hr><option>b"sv, "quirks html(head body(select(option('a') option('b'))))"},
    {u"<table><tr><td><select><hr>a"sv, "quirks html(head body(table(tbody(tr(td(select('a')))))))"},
    {u"<head><noscript><head>x"sv, "quirks html(head(noscript) body('x'))"},
    {u"<head><noscript><link></noscript><head>x"sv, "quirks html(head(noscript(link)) body('x'))"},
    {u"<p>a<search>b</p>c</search>d"sv, "quirks html(head body(p('a' search('b')) 'cd'))"},
    {u"<a>1<b>2<i>3<s>4<u>5<div>6</a>7"sv, "quirks html(head body(a('1' b('2' i('3' s('4' u('5'))))) i(s(u(div(a('6') '7'))))))"},
    {u"<b><a><i><u><s><tt><p>1</b>2</a>3"sv, "quirks html(head body(b(a(i(u(s(tt))))) u(s(tt)) u(s(tt(p(a(b('1') '2') '3'))))))"},
    {u"</a>x"sv, "quirks html(head body('x'))"},
    {u"<p></a>x"sv, "quirks html(head body(p('x')))"},
    {u"<a></p></a>x"sv, "quirks html(head body(a(p) 'x'))"},
    {u"<nobr><p></nobr></p>x"sv, "quirks html(head body(nobr p(nobr) 'x'))"},
    {u"<div><template shadowrootmode=open>a</template>b"sv, "quirks html(head body(div(template[shadowrootmode=open]({'a'}) 'b')))"},
    {u"<div><template shadowrootmode=closed><p>a"sv, "quirks html(head body(div(template[shadowrootmode=closed]({p('a')}))))"},
    {u"<template>a</q>b</q>c"sv, "quirks html(head(template({'a' 'b' 'c'})) body)"},
    {u"<template>a<b>c</b>d</q>e"sv, "quirks html(head(template({'a' b('c') 'd' 'e'})) body)"},
    {u"<b><title>a</title>c</b>d"sv, "quirks html(head body(b(title('a') 'c') 'd'))"},
    {u"<svg><title><title>a</title>b</title>c"sv, "quirks html(head body(svg svg(svg title(title('a') 'b') 'c')))"},
    {u"<head><noscript>"sv, "quirks html(head(noscript) body)"},
    {u"<noscript><link> "sv, "quirks html(head(noscript(link ' ')) body)"},
};

constexpr PrefixCase Prefixes[] = {
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 2, 2, "quirks <!----> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 3, 7, "noquirks "},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 8, 8, "quirks <!--DOCTYP--> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 9, 10, "quirks <!- - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 11, 11, "quirks <!h - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 12, 12, "quirks <!ht - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 13, 13, "quirks <!htm - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 14, 15, "quirks <!html - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 16, 19, "noquirks "},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 20, 23, "quirks <!html - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 24, 27, "quirks <!html a -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 28, 30, "quirks <!html a b> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 31, 32, "noquirks <!html a b> html(head body)"},
    {u"<!DOCTYPE html PUBLIC \"a\" 'b' c>x"sv, 33, 33, "noquirks <!html a b> html(head body('x'))"},
    {u"<!doctype html SYSTEM'a'>x"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<!doctype html SYSTEM'a'>x"sv, 2, 2, "quirks <!----> html(head body)"},
    {u"<!doctype html SYSTEM'a'>x"sv, 3, 7, "noquirks "},
    {u"<!doctype html SYSTEM'a'>x"sv, 8, 8, "quirks <!--doctyp--> html(head body)"},
    {u"<!doctype html SYSTEM'a'>x"sv, 9, 10, "quirks <!- - -> html(head body)"},
    {u"<!doctype html SYSTEM'a'>x"sv, 11, 11, "quirks <!h - -> html(head body)"},
    {u"<!doctype html SYSTEM'a'>x"sv, 12, 12, "quirks <!ht - -> html(head body)"},
    {u"<!doctype html SYSTEM'a'>x"sv, 13, 13, "quirks <!htm - -> html(head body)"},
    {u"<!doctype html SYSTEM'a'>x"sv, 14, 15, "quirks <!html - -> html(head body)"},
    {u"<!doctype html SYSTEM'a'>x"sv, 16, 19, "noquirks "},
    {u"<!doctype html SYSTEM'a'>x"sv, 20, 22, "quirks <!html - -> html(head body)"},
    {u"<!doctype html SYSTEM'a'>x"sv, 23, 24, "quirks <!html - a> html(head body)"},
    {u"<!doctype html SYSTEM'a'>x"sv, 25, 25, "noquirks <!html - a> html(head body)"},
    {u"<!doctype html SYSTEM'a'>x"sv, 26, 26, "noquirks <!html - a> html(head body('x'))"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 2, 2, "quirks <!----> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 3, 7, "noquirks "},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 8, 8, "quirks <!--DOCTYP--> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 9, 10, "quirks <!- - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 11, 11, "quirks <!h - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 12, 12, "quirks <!ht - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 13, 13, "quirks <!htm - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 14, 15, "quirks <!html - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 16, 19, "noquirks "},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 20, 22, "quirks <!html - -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 23, 25, "quirks <!html a -> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 26, 27, "quirks <!html a b> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 28, 28, "noquirks <!html a b> html(head body)"},
    {u"<!DOCTYPE html PUBLIC'a'\"b\">x"sv, 29, 29, "noquirks <!html a b> html(head body('x'))"},
    {u"<!DOCTYPE html bogus \"a\">x"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<!DOCTYPE html bogus \"a\">x"sv, 2, 2, "quirks <!----> html(head body)"},
    {u"<!DOCTYPE html bogus \"a\">x"sv, 3, 7, "noquirks "},
    {u"<!DOCTYPE html bogus \"a\">x"sv, 8, 8, "quirks <!--DOCTYP--> html(head body)"},
    {u"<!DOCTYPE html bogus \"a\">x"sv, 9, 10, "quirks <!- - -> html(head body)"},
    {u"<!DOCTYPE html bogus \"a\">x"sv, 11, 11, "quirks <!h - -> html(head body)"},
    {u"<!DOCTYPE html bogus \"a\">x"sv, 12, 12, "quirks <!ht - -> html(head body)"},
    {u"<!DOCTYPE html bogus \"a\">x"sv, 13, 13, "quirks <!htm - -> html(head body)"},
    {u"<!DOCTYPE html bogus \"a\">x"sv, 14, 25, "quirks <!html - -> html(head body)"},
    {u"<!DOCTYPE html bogus \"a\">x"sv, 26, 26, "quirks <!html - -> html(head body('x'))"},
    {u"<!DOCTYPE  >x"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<!DOCTYPE  >x"sv, 2, 2, "quirks <!----> html(head body)"},
    {u"<!DOCTYPE  >x"sv, 3, 7, "noquirks "},
    {u"<!DOCTYPE  >x"sv, 8, 8, "quirks <!--DOCTYP--> html(head body)"},
    {u"<!DOCTYPE  >x"sv, 9, 12, "quirks <!- - -> html(head body)"},
    {u"<!DOCTYPE  >x"sv, 13, 13, "quirks <!- - -> html(head body('x'))"},
    {u"<p a = '1' b=\"2\"c=3/d / e>x"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<p a = '1' b=\"2\"c=3/d / e>x"sv, 2, 25, "quirks html(head body)"},
    {u"<p a = '1' b=\"2\"c=3/d / e>x"sv, 26, 26, "quirks html(head body(p[a=1 b=2 c=3/d e=]))"},
    {u"<p a = '1' b=\"2\"c=3/d / e>x"sv, 27, 27, "quirks html(head body(p[a=1 b=2 c=3/d e=]('x')))"},
    {u"<!-- a--!-b- --->x"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<!-- a--!-b- --->x"sv, 2, 2, "quirks <!----> html(head body)"},
    {u"<!-- a--!-b- --->x"sv, 3, 3, "quirks <!-----> html(head body)"},
    {u"<!-- a--!-b- --->x"sv, 4, 4, "quirks <!----> html(head body)"},
    {u"<!-- a--!-b- --->x"sv, 5, 5, "quirks <!-- --> html(head body)"},
    {u"<!-- a--!-b- --->x"sv, 6, 9, "quirks <!-- a--> html(head body)"},
    {u"<!-- a--!-b- --->x"sv, 10, 10, "quirks <!-- a--!--> html(head body)"},
    {u"<!-- a--!-b- --->x"sv, 11, 12, "quirks <!-- a--!-b--> html(head body)"},
    {u"<!-- a--!-b- --->x"sv, 13, 15, "quirks <!-- a--!-b- --> html(head body)"},
    {u"<!-- a--!-b- --->x"sv, 16, 17, "quirks <!-- a--!-b- ---> html(head body)"},
    {u"<!-- a--!-b- --->x"sv, 18, 18, "quirks <!-- a--!-b- ---> html(head body('x'))"},
    {u"<!--->x"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<!--->x"sv, 2, 2, "quirks <!----> html(head body)"},
    {u"<!--->x"sv, 3, 3, "quirks <!-----> html(head body)"},
    {u"<!--->x"sv, 4, 6, "quirks <!----> html(head body)"},
    {u"<!--->x"sv, 7, 7, "quirks <!----> html(head body('x'))"},
    {u"<!x>y"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<!x>y"sv, 2, 2, "quirks <!----> html(head body)"},
    {u"<!x>y"sv, 3, 4, "quirks <!--x--> html(head body)"},
    {u"<!x>y"sv, 5, 5, "quirks <!--x--> html(head body('y'))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 2, 4, "quirks html(head body)"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 5, 5, "quirks html(head body(svg svg))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 6, 6, "quirks html(head body(svg svg('<')))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 7, 7, "quirks html(head body(svg svg(<!---->)))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 8, 12, "quirks html(head body(svg svg))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 13, 13, "quirks html(head body(svg svg(<!--[CDATA-->)))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 14, 14, "quirks html(head body(svg svg))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 15, 15, "quirks html(head body(svg svg('a')))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 16, 16, "quirks html(head body(svg svg('a]')))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 17, 17, "quirks html(head body(svg svg('a]b')))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 18, 18, "quirks html(head body(svg svg('a]b]')))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 19, 19, "quirks html(head body(svg svg('a]b]]')))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 20, 20, "quirks html(head body(svg svg('a]b]]c')))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 21, 21, "quirks html(head body(svg svg('a]b]]c]')))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 22, 22, "quirks html(head body(svg svg('a]b]]c]]')))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 23, 23, "quirks html(head body(svg svg('a]b]]c')))"},
    {u"<svg><![CDATA[a]b]]c]]>d"sv, 24, 24, "quirks html(head body(svg svg('a]b]]cd')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 1, 1, "quirks html(head body('<'))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 2, 43, "quirks html(head body)"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 44, 44, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 45, 45, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('&')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 46, 46, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('&n')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 47, 47, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('&no')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 48, 48, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u00ac')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 49, 49, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u00aci')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 50, 50, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u00acin')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 51, 51, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 52, 52, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209&')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 53, 53, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209&#')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 54, 54, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209&#x')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 55, 55, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209\\u0001')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 56, 56, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209\\u001f')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 57, 57, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209\\u01f6')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 58, 58, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209\\u1f60')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 59, 60, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209\\ud83d\\ude00')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 61, 61, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209\\ud83d\\ude00&')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 62, 62, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209\\ud83d\\ude00&#')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 63, 63, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209\\ud83d\\ude00\\u0001')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 64, 65, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209\\ud83d\\ude00\\u000c')))"},
    {u"<a b=&amp;c&lt=d&lte e=\"&not;&notit&notin;\">&notin;&#x1F600;&#12;x"sv, 66, 66, "quirks html(head body(a[b=&c&lt=d&lte e=\\u00ac&notit\\u2209]('\\u2209\\ud83d\\ude00\\u000cx')))"},
};

void TestTrees() {
    int failures = 0;
    for (const ParserCase& test : Cases) {
        for (const std::size_t pieceLength : {test.input.size() + 1, std::size_t{1}, std::size_t{3}}) {
            const std::string tree = ParseInPieces(test.input, pieceLength);
            if (tree == test.tree) continue;
            std::fprintf(stderr, "case %d in pieces of %zu\n  expected %s\n  received %s\n", static_cast<int>(&test - Cases), pieceLength, std::string(test.tree).c_str(), tree.c_str());
            ++failures;
        }
    }
    Require(!failures);
}

void TestInputEndingEarly() {
    int failures = 0;
    for (const PrefixCase& test : Prefixes) {
        for (std::size_t length = test.shortest; length <= test.longest; ++length) {
            const std::string tree = ParseWhole(test.input.substr(0, length));
            if (tree == test.tree) continue;
            std::fprintf(stderr, "prefix %d, length %zu\n  expected %s\n  received %s\n", static_cast<int>(&test - Prefixes), length, std::string(test.tree).c_str(), tree.c_str());
            ++failures;
        }
    }
    Require(!failures);
}

void TestScriptingFlag() {
    Require(ParseWhole(u"<noscript><p>a</p></noscript>b", true) == "quirks html(head(noscript('<p>a</p>')) body('b'))");
    Require(ParseWhole(u"<body><noscript><p>a</p></noscript>b", false) == "quirks html(head body(noscript(p('a')) 'b'))");
    Require(ParseWhole(u"<script></script><script type=x></script>a", true) == "quirks html(head(script script[type=x]) body('a'))");
}

constexpr std::u16string_view ScriptsThatNeverRun[] = {
    u"<script type=application/json>{\"a\":1}</script>",
    u"<script type='text/template'><b></script>",
    u"<script type=' module '>a</script>",
    u"<script language=vbscript>a</script>",
    u"<script type='' language=vbscript>a</script>",
    u"<script type language=python>a</script>",
    u"<script type=importmap>{}</script>",
    u"<script type=ImportMap src=x></script>",
    u"<script nomodule>a</script>",
    u"<script for=button event=onload>a</script>",
    u"<script for=window event=onclick>a</script>",
    u"<script src=' '>a</script>",
    u"<script type=module src=''></script>",
    u"<template><script>a</script></template>",
    u"<svg><script type=application/json>a</script></svg>",
    u"<svg><script></script></svg>",
};

constexpr std::u16string_view ScriptsThatRun[] = {
    u"<script>a</script>",
    u"<script src=a></script>",
    u"<script type=''>a</script>",
    u"<script type=' Text/JavaScript '>a</script>",
    u"<script type=MODULE>a</script>",
    u"<script type=module nomodule>a</script>",
    u"<script type='' language=javascript>a</script>",
    u"<script language=''>a</script>",
    u"<script language=JavaScript1.3>a</script>",
    u"<script language=javascript1&#14;6>a</script>",
    u"<script for=' Window ' event='onload()'>a</script>",
    u"<script for=window event='onload&#8;)'>a</script>",
    u"<script event=onclick>a</script>",
    u"<svg><script>a</script></svg>",
    u"<svg><script href=a></script></svg>",
    u"<svg><script xlink:href=a></script></svg>",
    u"<svg><script nomodule>a</script></svg>",
};

template <typename TFunction>
void RequireNotImplemented(TFunction function, std::string_view name, std::source_location location = std::source_location::current()) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).starts_with(name), location);
        return;
    }
    Require(false, location);
}

void TestScripts() {
    for (const std::u16string_view input : ScriptsThatNeverRun) {
        const std::string tree = ParseWhole(input, true);
        Require(tree.find("script") != std::string::npos && tree == ParseWhole(input, false));
    }
    for (const std::u16string_view input : ScriptsThatRun) {
        RequireNotImplemented([&] { ParseWhole(input, true); }, "WebCore::ScriptElement::prepareScript");
        Require(ParseWhole(input, false).find("script") != std::string::npos);
    }
    RequireNotImplemented([] { ParseWhole(u"<script src='' onerror=a></script>", true); }, "WebCore::ScriptElement::dispatchErrorEvent");
    ProgramSdkVersion::Set(0x05500000u);
    ParseWhole(u"<script language=javascript1&#14;6>a</script>", true);
    RequireNotImplemented([] { ParseWhole(u"<script language=JavaScript1.6>a</script>", true); }, "WebCore::ScriptElement::prepareScript");
    ProgramSdkVersion::Set(0x06000000u);
    RequireNotImplemented([] { ParseWhole(u"<script language=javascript1&#14;6>a</script>", true); }, "WebCore::ScriptElement::prepareScript");
}

void TestCdataEndings() {
    const struct {
        std::u16string_view input;
        std::string_view before616;
        std::string_view since616;
    } cases[] = {
        {u"<svg><![CDATA[a]]>b", "'ab'", "'ab'"},
        {u"<svg><![CDATA[a]]]>b", "'a]]]>b'", "'a]b'"},
        {u"<svg><![CDATA[a]]]]>b", "'a]]b'", "'a]]b'"},
        {u"<svg><![CDATA[]]]]]>b]]>c", "']]]]]>bc'", "']]]b]]>c'"},
        {u"<svg><![CDATA[a]]]b]]>c", "'a]]]bc'", "'a]]]bc'"},
        {u"<svg><![CDATA[a]]]", "'a]]]'", "'a]]]'"},
    };
    for (const std::uint32_t sdkVersion : {0u, 0x05500000u, 0x06000000u, 0x08600000u, 0x09000000u}) {
        ProgramSdkVersion::Set(sdkVersion);
        for (const auto& test : cases) {
            const std::string_view text = sdkVersion == 0x09000000u ? test.since616 : test.before616;
            for (const std::size_t pieceLength : {test.input.size() + 1, std::size_t{1}, std::size_t{3}})
                Require(ParseInPieces(test.input, pieceLength) == "quirks html(head body(svg svg(" + std::string(text) + ")))");
        }
    }
    ProgramSdkVersion::Set(0);
}

void TestFormEndTags() {
    const struct {
        std::u16string_view input;
        std::string_view before616;
        std::string_view since616;
    } cases[] = {
        {u"<template><form><form></form><i></i></form></template>", "quirks html(head(template({form(form) i})) body)", "quirks html(head(template({form(form i)})) body)"},
        {u"<form><table><td></form></table><form></form><i>", "quirks html(head body(form(table(tbody(tr(td))) form) i))", "quirks html(head body(form(table(tbody(tr(td))) form i)))"},
        {u"<form><p></form><i>", "quirks html(head body(form(p) i))", "quirks html(head body(form(p) i))"},
    };
    for (const std::uint32_t sdkVersion : {0u, 0x05500000u, 0x06000000u, 0x08600000u, 0x09000000u}) {
        ProgramSdkVersion::Set(sdkVersion);
        for (const auto& test : cases) Require(ParseWhole(test.input) == (sdkVersion == 0x09000000u ? test.since616 : test.before616));
    }
    ProgramSdkVersion::Set(0);
}

int SiblingCount(const Dom::Node& parent) {
    int count = 0;
    for (const Dom::Node* child = Dom::FirstChild(parent); child; child = child->next) ++count;
    return count;
}

void TestLimits() {
    std::u16string deep;
    for (int index = 0; index < 600; ++index) deep += u"<div>";
    const Dom::Ref<Dom::Document> document = Html::ParseDocument(deep + u"x", false);
    int depth = 0;
    const Dom::Node* node = document.Get();
    while (Dom::FirstChild(*node)) {
        node = WebCoreAbi::LastChild(*node);
        ++depth;
    }
    Require(depth == 514);
    Require(SiblingCount(*node->parentNode->parentNode) == 90);

    constexpr int TemplateCount = 50000;
    std::u16string templates;
    for (int index = 0; index < TemplateCount; ++index) templates += u"<template>";
    const Dom::Ref<Dom::Document> nestedTemplates = Html::ParseDocument(templates, false);
    const Dom::Node* inner = Dom::FirstChild(*Dom::FirstChild(*nestedTemplates));
    int templateDepth = 0;
    while (const Dom::ContainerNode* content = Dom::TemplateContentIfExists(*Dom::FirstChild(*inner))) {
        if (!content->firstChild) break;
        inner = content;
        ++templateDepth;
    }
    Require(templateDepth == 510 && SiblingCount(*inner) == TemplateCount - templateDepth);

    Require(ParseWhole(u"<template><col>ab cd  e ") == "quirks html(head(template({col ' ' '  ' ' '})) body)");
    constexpr unsigned WordCount = 100000;
    std::u16string words = u"<template><col>";
    for (unsigned index = 0; index < WordCount; ++index) words += u"a ";
    const Dom::Ref<Dom::Document> columnWords = Html::ParseDocument(words, false);
    const Dom::ContainerNode* columns = Dom::TemplateContentIfExists(*Dom::FirstChild(*Dom::FirstChild(*Dom::FirstChild(*columnWords))));
    unsigned spaces = 0;
    for (const Dom::Node* text = columns->firstChild->next; text; text = text->next) spaces += static_cast<const Dom::CharacterData*>(text)->data->length;
    Require(spaces == WordCount);

    const Dom::Ref<Dom::Document> longText = Html::ParseDocument(std::u16string(70000, u'x'), false);
    const Dom::Node* text = Dom::FirstChild(*Dom::BodyOf(*longText));
    Require(static_cast<const Dom::CharacterData*>(text)->data->length == 65536);
    Require(static_cast<const Dom::CharacterData*>(text->next)->data->length == 4464 && !text->next->next);

    const Dom::Ref<Dom::Document> pairs = Html::ParseDocument(u"x" + std::u16string(65534, u'\u0416') + u"\U0001f600y", false);
    const Dom::Node* beforePair = Dom::FirstChild(*Dom::BodyOf(*pairs));
    Require(static_cast<const Dom::CharacterData*>(beforePair)->data->length == 65534);
    Require(static_cast<const Dom::CharacterData*>(beforePair->next)->data->length == 4);

    const std::u16string almostFull = std::u16string(65535, u'x') + u"</q>";
    const Dom::Ref<Dom::Document> pairAtTheLimit = Html::ParseDocument(almostFull + u"\U0001f600y", false);
    const Dom::Node* joined = Dom::FirstChild(*Dom::BodyOf(*pairAtTheLimit));
    Require(static_cast<const Dom::CharacterData*>(joined)->data->length == 65538 && !joined->next);

    const Dom::Ref<Dom::Document> markAtTheLimit = Html::ParseDocument(almostFull + u"e\u0301y", false);
    const Dom::Node* full = Dom::FirstChild(*Dom::BodyOf(*markAtTheLimit));
    Require(static_cast<const Dom::CharacterData*>(full)->data->length == 65535);
    Require(static_cast<const Dom::CharacterData*>(full->next)->data->length == 3 && !full->next->next);

    const Dom::Ref<Dom::Document> joinedHearts = Html::ParseDocument(std::u16string(65534, u'x') + u"\u2764\u200d\u2764y", false);
    const Dom::Node* beforeHearts = Dom::FirstChild(*Dom::BodyOf(*joinedHearts));
    Require(static_cast<const Dom::CharacterData*>(beforeHearts)->data->length == 65534);
    Require(static_cast<const Dom::CharacterData*>(beforeHearts->next)->data->length == 4 && !beforeHearts->next->next);

    const Dom::Ref<Dom::Document> marks = Html::ParseDocument(u"x" + std::u16string(70000, u'\u0301') + u"y", false);
    const Dom::Node* unbreakable = Dom::FirstChild(*Dom::BodyOf(*marks));
    Require(static_cast<const Dom::CharacterData*>(unbreakable)->data->length == 70002 && !unbreakable->next);

    const std::u16string manyMarks = u"x" + std::u16string(70000, u'\u0301') + u"</q>";
    const Dom::Ref<Dom::Document> textAfterTooLongText = Html::ParseDocument(manyMarks + u"abc</q>def", false);
    const Dom::Node* tooLong = Dom::FirstChild(*Dom::BodyOf(*textAfterTooLongText));
    Require(static_cast<const Dom::CharacterData*>(tooLong)->data->length == 70007 && !tooLong->next);

    const Dom::Ref<Dom::Document> longTextAfterTooLongText = Html::ParseDocument(manyMarks + std::u16string(70000, u'y'), false);
    const Dom::Node* growing = Dom::FirstChild(*Dom::BodyOf(*longTextAfterTooLongText));
    Require(static_cast<const Dom::CharacterData*>(growing)->data->length == 140001 && !growing->next);

    const Dom::Ref<Dom::Document> textAfterFullText = Html::ParseDocument(std::u16string(65536, u'x') + u"</q>yz", false);
    const Dom::Node* fullText = Dom::FirstChild(*Dom::BodyOf(*textAfterFullText));
    Require(static_cast<const Dom::CharacterData*>(fullText)->data->length == 65536);
    Require(static_cast<const Dom::CharacterData*>(fullText->next)->data->length == 2 && !fullText->next->next);

    const Dom::Ref<Dom::Document> lineBreakAtTheLimit = Html::ParseDocument(std::u16string(65535, u'x') + u"&#13;\nyz", false);
    const Dom::Node* beforeLineBreak = Dom::FirstChild(*Dom::BodyOf(*lineBreakAtTheLimit));
    Require(static_cast<const Dom::CharacterData*>(beforeLineBreak)->data->length == 65535);
    Require(static_cast<const Dom::CharacterData*>(beforeLineBreak->next)->data->length == 4 && !beforeLineBreak->next->next);

    const Dom::Ref<Dom::Document> wideTextAfterFullText = Html::ParseDocument(std::u16string(65536, u'x') + u"</q>\u0416z", false);
    const Dom::Node* fullLatinText = Dom::FirstChild(*Dom::BodyOf(*wideTextAfterFullText));
    Require(static_cast<const Dom::CharacterData*>(fullLatinText)->data->length == 65536);
    Require(static_cast<const Dom::CharacterData*>(fullLatinText->next)->data->length == 2 && !fullLatinText->next->next);
}

void TestReferenceAtTheEndOfAPiece() {
    constexpr std::u16string_view Start = u"<template>&notin;";
    const std::u16string input = std::u16string(Start) + u"x";
    Require(ParseInPieces(input, Start.size()) == ParseWhole(input));
    Require(ParseWhole(Start) == "quirks html(head(template({'\\u2209'})) body)");
}

void TestNodeLifetime() {
    Dom::Ref<Dom::Document> document = Html::ParseDocument(u"<div id=a><p>x</p></div><template><b></b></template>", false);
    const WtfAbi::String id = WtfAbi::AtomFrom(std::string_view("a"));
    Dom::Ref<Dom::Element> element(Dom::ElementById(document->scope, *id.impl));
    Require(static_cast<bool>(element));
    const Dom::Document* const owner = document.Get();
    document = nullptr;
    Require(&Dom::DocumentOf(*element) == owner);
    Require(!element->parentNode && !element->next && !Dom::HasFlag(*element, WebCoreAbi::NodeFlagIsConnected));
    Require(Describe(*element) == "div[id=a](p('x'))");
    Require(!Dom::ElementById(owner->scope, *id.impl));
    const unsigned referencesWithElement = id.impl->refCount;
    element = nullptr;
    Require(id.impl->refCount < referencesWithElement);
}

void TestFinishedElements() {
    constexpr std::pair<std::u16string_view, std::string_view> documents[] = {
        {u"<p>x"sv, "html body p"sv}, {u""sv, "html"sv}, {u"</p>"sv, "html"sv}, {u"<head></head><p>x"sv, "html head body p"sv}, {u"<body></body>"sv, "html body"sv}};
    for (const auto& [input, expected] : documents) {
        const Dom::Ref<Dom::Document> document = Html::ParseDocument(input, false);
        std::string finished;
        for (const Dom::Node* node = document->firstChild; node; node = Dom::NextInTree(*node, nullptr))
            if (node->nodeFlags & WebCoreAbi::NodeFlagIsParsingChildrenFinished && Dom::As<Dom::Element>(node)) finished += (finished.empty() ? "" : " ") + Describe(*node).substr(0, Describe(*node).find('('));
        Require(finished == expected);
    }
}

void TestSpecialElements() {
    const Dom::Ref<Dom::Document> document = Html::ParseDocument(u"", false);
    const auto isSpecial = [&](Dom::ElementName name) { return Html::StackItem(Dom::CreateElement(*document, Markup::NameForNode(name)), {}).IsSpecial(); };
    Require(isSpecial(Dom::ElementName::HTML_command) && isSpecial(Dom::ElementName::HTML_title) && isSpecial(Dom::ElementName::HTML_li));
    Require(!isSpecial(Dom::ElementName::HTML_b) && !isSpecial(Dom::ElementName::HTML_option));
}

struct ThreadExitMemory {
    ~ThreadExitMemory() {
        static std::vector<std::vector<unsigned char>> blocks;
        for (std::size_t size = 16; size <= 512; size += 8) {
            for (int index = 0; index < 400; ++index) blocks.emplace_back(size, static_cast<unsigned char>(0x55));
        }
    }
};

void TestTextDocuments() {
    constexpr ParserCase documents[] = {
        {u""sv, "quirks html(head body)"},
        {u"\n<b>&amp;\r\n"sv, "quirks html(head body(pre[style=word-wrap:\\u0020break-word;\\u0020white-space:\\u0020pre-wrap;]('\\n<b>&amp;\\n')))"},
    };
    for (const auto& [input, tree] : documents) {
        const auto document = Html::CreateTextDocument({}, {});
        Html::DocumentParser parser(*document);
        for (const auto character : input) {
            parser.BeginPlainText();
            parser.Append({&character, 1});
        }
        parser.Finish();
        Require(DescribeDocument(*document) == tree && document->compatibilityModeLocked);
        Require(document->documentClasses == (WebCoreAbi::DocumentClassHTML | WebCoreAbi::DocumentClassText));
    }
}

void TestParserOnThreads() {
    constexpr std::u16string_view Input = u"<p id=p>a</p><svg viewbox=1 xlink:href=u><g></g></svg><math definitionurl=b></math><q-r s=t></q-r>";
    const std::string expected = ParseWhole(Input);
    Dom::Ref<Dom::Document> document;
    std::string fromThread;
    WtfAbi::String nameFromThread;
    for (int run = 0; run < 3; ++run) {
        std::thread([&] {
            WtfAbi::StringImpl* localName = Markup::NameForNode(Dom::ElementName::HTML_div).LocalName();
            localName->refCount += 2;
            nameFromThread = WtfAbi::String(localName);
            fromThread = ParseWhole(Input);
            static_cast<void>(HostThreadLocal<ThreadExitMemory, ThreadExitMemory>());
            document = Html::ParseDocument(Input, false);
        }).join();
        Require(nameFromThread.impl->refCount == 2);
        Require(fromThread == expected && document->documentElement);
    }
    document = nullptr;

    document = Html::ParseDocument(Input, false);
    std::thread([&] { document = nullptr; }).join();
    Require(ParseWhole(Input) == expected);
}

struct DocumentAfterTheTables {
    ~DocumentAfterTheTables() {
        if (!document) return;
        const auto& observers = Dom::FormIdObserversOf(*document);
        const WtfAbi::StringImpl* id = Dom::AttributeValue(*button, Dom::NodeName::formAttr);
        Require(Dom::ElementNameOf(*form) == Dom::ElementName::HTML_form && Dom::IsFormAssociated(*button));
        Require(Dom::FormOwnerOf(*button) == form && Dom::ElementById(document->scope, *id) == form && observers.size() == 1);
        Dom::ParserRemoveChild(*form->parentNode, *form);
        Require(!Dom::FormOwnerOf(*button) && !Dom::ElementById(document->scope, *id));
        Dom::ParserRemoveChild(*button->parentNode, *button);
        Require(observers.empty());
        document = nullptr;
        *isReleased = true;
    }

    Dom::Ref<Dom::Document> document;
    Dom::Element* form = nullptr;
    Dom::Element* button = nullptr;
    bool* isReleased = nullptr;
};

void TestDocumentAfterTheTables() {
    bool isReleased = false;
    std::thread([&] {
        auto& last = HostThreadLocal<DocumentAfterTheTables, DocumentAfterTheTables>();
        static_cast<void>(HostThreadLocal<ThreadExitMemory, ThreadExitMemory>());
        last.document = Html::ParseDocument(u"<base href=u><form id=f><input name=a></form><button form=f></button>", false);
        last.form = Dom::As<Dom::Element>(Dom::BodyOf(*last.document)->firstChild);
        last.button = Dom::As<Dom::Element>(last.form->next);
        last.isReleased = &isReleased;
    }).join();
    Require(isReleased);
}

}

int main() {
    ProgramSdkVersion::Set(0);
    try {
        TestTrees();
        TestInputEndingEarly();
        TestScriptingFlag();
        TestScripts();
        TestCdataEndings();
        TestFormEndTags();
        TestLimits();
        TestReferenceAtTheEndOfAPiece();
        TestNodeLifetime();
        TestFinishedElements();
        TestSpecialElements();
        TestTextDocuments();
        TestParserOnThreads();
        TestDocumentAfterTheTables();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "unexpected exception: %s\n", error.what());
        return 1;
    }
    return 0;
}
