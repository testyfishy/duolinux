#include "entity_memory.h"
#include "calibre_config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace duoread {

namespace {

QString sanitizeNoteKey(const QString &key) {
    QString out;
    out.reserve(key.size());
    for (const QChar c : key) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    return out.isEmpty() ? QStringLiteral("novel") : out;
}

const QSet<QString> &englishStopwords() {
    static const QSet<QString> kStop = {
        // Articles, pronouns, conjunctions, prepositions, auxiliaries
        QStringLiteral("the"), QStringLiteral("a"), QStringLiteral("an"),
        QStringLiteral("and"), QStringLiteral("or"), QStringLiteral("but"),
        QStringLiteral("nor"), QStringLiteral("for"), QStringLiteral("yet"),
        QStringLiteral("so"), QStringLiteral("in"), QStringLiteral("on"),
        QStringLiteral("at"), QStringLiteral("to"), QStringLiteral("from"),
        QStringLiteral("by"), QStringLiteral("with"), QStringLiteral("about"),
        QStringLiteral("into"), QStringLiteral("over"), QStringLiteral("under"),
        QStringLiteral("through"), QStringLiteral("between"), QStringLiteral("among"),
        QStringLiteral("after"), QStringLiteral("before"), QStringLiteral("during"),
        QStringLiteral("since"), QStringLiteral("until"), QStringLiteral("unless"),
        QStringLiteral("while"), QStringLiteral("whereas"), QStringLiteral("although"),
        QStringLiteral("though"), QStringLiteral("because"), QStringLiteral("however"),
        QStringLiteral("therefore"), QStringLiteral("meanwhile"), QStringLiteral("instead"),
        QStringLiteral("otherwise"), QStringLiteral("furthermore"), QStringLiteral("moreover"),
        QStringLiteral("nevertheless"), QStringLiteral("nonetheless"), QStringLiteral("besides"),
        QStringLiteral("indeed"), QStringLiteral("actually"), QStringLiteral("honestly"),
        QStringLiteral("anyway"), QStringLiteral("anyhow"), QStringLiteral("perhaps"),
        QStringLiteral("maybe"), QStringLiteral("probably"), QStringLiteral("possibly"),
        QStringLiteral("certainly"), QStringLiteral("surely"), QStringLiteral("clearly"),
        QStringLiteral("obviously"), QStringLiteral("suddenly"), QStringLiteral("slowly"),
        QStringLiteral("quickly"), QStringLiteral("quietly"), QStringLiteral("gently"),
        QStringLiteral("finally"), QStringLiteral("eventually"), QStringLiteral("immediately"),
        QStringLiteral("instantly"), QStringLiteral("gradually"), QStringLiteral("silently"),
        QStringLiteral("carefully"), QStringLiteral("naturally"), QStringLiteral("normally"),
        QStringLiteral("usually"), QStringLiteral("always"), QStringLiteral("never"),
        QStringLiteral("often"), QStringLiteral("sometimes"), QStringLiteral("already"),
        QStringLiteral("still"), QStringLiteral("even"), QStringLiteral("just"),
        QStringLiteral("only"), QStringLiteral("also"), QStringLiteral("again"),
        QStringLiteral("once"), QStringLiteral("twice"), QStringLiteral("soon"),
        QStringLiteral("now"), QStringLiteral("then"), QStringLiteral("here"),
        QStringLiteral("there"), QStringLiteral("where"), QStringLiteral("when"),
        QStringLiteral("what"), QStringLiteral("which"), QStringLiteral("who"),
        QStringLiteral("whom"), QStringLiteral("whose"), QStringLiteral("why"),
        QStringLiteral("how"), QStringLiteral("if"), QStringLiteral("as"),
        QStringLiteral("than"), QStringLiteral("that"), QStringLiteral("this"),
        QStringLiteral("these"), QStringLiteral("those"), QStringLiteral("such"),
        QStringLiteral("each"), QStringLiteral("every"), QStringLiteral("either"),
        QStringLiteral("neither"), QStringLiteral("both"), QStringLiteral("all"),
        QStringLiteral("some"), QStringLiteral("any"), QStringLiteral("many"),
        QStringLiteral("much"), QStringLiteral("most"), QStringLiteral("more"),
        QStringLiteral("few"), QStringLiteral("several"), QStringLiteral("other"),
        QStringLiteral("another"), QStringLiteral("none"), QStringLiteral("nothing"),
        QStringLiteral("something"), QStringLiteral("anything"), QStringLiteral("everything"),
        QStringLiteral("someone"), QStringLiteral("anyone"), QStringLiteral("everyone"),
        QStringLiteral("nobody"), QStringLiteral("somebody"), QStringLiteral("everybody"),
        QStringLiteral("he"), QStringLiteral("she"), QStringLiteral("it"),
        QStringLiteral("they"), QStringLiteral("we"), QStringLiteral("you"),
        QStringLiteral("i"), QStringLiteral("his"), QStringLiteral("her"),
        QStringLiteral("its"), QStringLiteral("their"), QStringLiteral("our"),
        QStringLiteral("your"), QStringLiteral("my"), QStringLiteral("him"),
        QStringLiteral("them"), QStringLiteral("us"), QStringLiteral("me"),
        QStringLiteral("himself"), QStringLiteral("herself"), QStringLiteral("itself"),
        QStringLiteral("themselves"), QStringLiteral("ourselves"), QStringLiteral("yourself"),
        QStringLiteral("myself"), QStringLiteral("is"), QStringLiteral("am"),
        QStringLiteral("are"), QStringLiteral("was"), QStringLiteral("were"),
        QStringLiteral("be"), QStringLiteral("been"), QStringLiteral("being"),
        QStringLiteral("have"), QStringLiteral("has"), QStringLiteral("had"),
        QStringLiteral("do"), QStringLiteral("does"), QStringLiteral("did"),
        QStringLiteral("will"), QStringLiteral("would"), QStringLiteral("shall"),
        QStringLiteral("should"), QStringLiteral("can"), QStringLiteral("could"),
        QStringLiteral("may"), QStringLiteral("might"), QStringLiteral("must"),
        // Common dialogue/sentence starters & book structural terms
        QStringLiteral("yes"), QStringLiteral("no"), QStringLiteral("not"),
        QStringLiteral("well"), QStringLiteral("oh"), QStringLiteral("ah"),
        QStringLiteral("uh"), QStringLiteral("um"), QStringLiteral("hey"),
        QStringLiteral("hi"), QStringLiteral("hello"), QStringLiteral("wait"),
        QStringLiteral("stop"), QStringLiteral("look"), QStringLiteral("listen"),
        QStringLiteral("come"), QStringLiteral("go"), QStringLiteral("back"),
        QStringLiteral("right"), QStringLiteral("left"), QStringLiteral("good"),
        QStringLiteral("great"), QStringLiteral("fine"), QStringLiteral("sure"),
        QStringLiteral("okay"), QStringLiteral("ok"), QStringLiteral("sorry"),
        QStringLiteral("please"), QStringLiteral("thank"), QStringLiteral("thanks"),
        QStringLiteral("really"), QStringLiteral("truly"), QStringLiteral("very"),
        QStringLiteral("too"), QStringLiteral("enough"), QStringLiteral("almost"),
        QStringLiteral("nearly"), QStringLiteral("quite"), QStringLiteral("rather"),
        QStringLiteral("let"), QStringLiteral("lets"), QStringLiteral("dont"),
        QStringLiteral("didnt"), QStringLiteral("cant"), QStringLiteral("wont"),
        QStringLiteral("isnt"), QStringLiteral("arent"), QStringLiteral("wasnt"),
        QStringLiteral("werent"), QStringLiteral("havent"), QStringLiteral("hasnt"),
        QStringLiteral("hadnt"), QStringLiteral("couldnt"), QStringLiteral("wouldnt"),
        QStringLiteral("shouldnt"), QStringLiteral("thats"), QStringLiteral("whats"),
        QStringLiteral("heres"), QStringLiteral("theres"), QStringLiteral("whos"),
        QStringLiteral("youre"), QStringLiteral("theyre"), QStringLiteral("were"),
        QStringLiteral("ive"), QStringLiteral("youve"), QStringLiteral("weve"),
        QStringLiteral("theyve"), QStringLiteral("ill"), QStringLiteral("youll"),
        QStringLiteral("hell"), QStringLiteral("shell"), QStringLiteral("well"),
        QStringLiteral("chapter"), QStringLiteral("prologue"), QStringLiteral("epilogue"),
        QStringLiteral("volume"), QStringLiteral("book"), QStringLiteral("part"),
        QStringLiteral("section"), QStringLiteral("interlude"), QStringLiteral("afterword"),
        QStringLiteral("author"), QStringLiteral("translator"), QStringLiteral("editor"),
        QStringLiteral("note"), QStringLiteral("notes"), QStringLiteral("end"),
        QStringLiteral("next"), QStringLiteral("previous"), QStringLiteral("first"),
        QStringLiteral("second"), QStringLiteral("third"), QStringLiteral("last"),
        QStringLiteral("one"), QStringLiteral("two"), QStringLiteral("three"),
        QStringLiteral("four"), QStringLiteral("five"), QStringLiteral("six"),
        QStringLiteral("seven"), QStringLiteral("eight"), QStringLiteral("nine"),
        QStringLiteral("ten"), QStringLiteral("hundred"), QStringLiteral("thousand"),
        QStringLiteral("monday"), QStringLiteral("tuesday"), QStringLiteral("wednesday"),
        QStringLiteral("thursday"), QStringLiteral("friday"), QStringLiteral("saturday"),
        QStringLiteral("sunday"), QStringLiteral("january"), QStringLiteral("february"),
        QStringLiteral("march"), QStringLiteral("april"), QStringLiteral("june"),
        QStringLiteral("july"), QStringLiteral("august"), QStringLiteral("september"),
        QStringLiteral("october"), QStringLiteral("november"), QStringLiteral("december"),
        QStringLiteral("today"), QStringLiteral("tomorrow"), QStringLiteral("yesterday"),
        QStringLiteral("morning"), QStringLiteral("afternoon"), QStringLiteral("evening"),
        QStringLiteral("night"), QStringLiteral("midnight"), QStringLiteral("noon"),
        QStringLiteral("time"), QStringLiteral("times"), QStringLiteral("moment"),
        QStringLiteral("day"), QStringLiteral("days"), QStringLiteral("year"),
        QStringLiteral("years"), QStringLiteral("way"), QStringLiteral("man"),
        QStringLiteral("woman"), QStringLiteral("people"), QStringLiteral("person"),
        QStringLiteral("thing"), QStringLiteral("things"), QStringLiteral("place"),
        QStringLiteral("life"), QStringLiteral("hand"), QStringLiteral("eyes"),
        QStringLiteral("voice"), QStringLiteral("head"), QStringLiteral("heart"),
        QStringLiteral("mind"), QStringLiteral("body"), QStringLiteral("face"),
        QStringLiteral("power"), QStringLiteral("strength"), QStringLiteral("energy"),
        QStringLiteral("light"), QStringLiteral("darkness"), QStringLiteral("air"),
        QStringLiteral("ground"), QStringLiteral("sky"), QStringLiteral("room"),
        QStringLiteral("door"), QStringLiteral("step"), QStringLiteral("word"),
        QStringLiteral("words"), QStringLiteral("name"), QStringLiteral("side"),
        QStringLiteral("even"), QStringLiteral("still"), QStringLiteral("within"),
        QStringLiteral("without"), QStringLiteral("behind"), QStringLiteral("beside"),
        QStringLiteral("across"), QStringLiteral("around"), QStringLiteral("above"),
        QStringLiteral("below"), QStringLiteral("inside"), QStringLiteral("outside"),
        QStringLiteral("toward"), QStringLiteral("towards"), QStringLiteral("against"),
        QStringLiteral("along"), QStringLiteral("upon"), QStringLiteral("beyond"),
        QStringLiteral("despite"), QStringLiteral("except"), QStringLiteral("unlike"),
        QStringLiteral("like"), QStringLiteral("just"), QStringLiteral("even"),
        QStringLiteral("after"), QStringLiteral("before"), QStringLiteral("since"),
    };
    return kStop;
}

const QSet<QString> &connectorWords() {
    static const QSet<QString> kConn = {
        QStringLiteral("of"), QStringLiteral("the"), QStringLiteral("de"),
        QStringLiteral("von"), QStringLiteral("van"), QStringLiteral("al"),
        QStringLiteral("el"), QStringLiteral("la"), QStringLiteral("del"),
    };
    return kConn;
}

QString classifyEntity(const QStringList &words) {
    static const QSet<QString> kSectWords = {
        QStringLiteral("sect"), QStringLiteral("clan"), QStringLiteral("guild"),
        QStringLiteral("order"), QStringLiteral("academy"), QStringLiteral("pavilion"),
        QStringLiteral("hall"), QStringLiteral("palace"), QStringLiteral("empire"),
        QStringLiteral("kingdom"), QStringLiteral("dynasty"), QStringLiteral("alliance"),
        QStringLiteral("association"), QStringLiteral("legion"), QStringLiteral("church"),
        QStringLiteral("cult"), QStringLiteral("house"), QStringLiteral("family"),
        QStringLiteral("court"), QStringLiteral("syndicate"), QStringLiteral("council"),
        QStringLiteral("federation"), QStringLiteral("tribe"), QStringLiteral("faction"),
        QStringLiteral("organization"), QStringLiteral("company"), QStringLiteral("corps"),
        QStringLiteral("division"), QStringLiteral("brotherhood"), QStringLiteral("covenant"),
    };
    static const QSet<QString> kPlaceWords = {
        QStringLiteral("mountain"), QStringLiteral("mount"), QStringLiteral("peak"),
        QStringLiteral("valley"), QStringLiteral("city"), QStringLiteral("town"),
        QStringLiteral("village"), QStringLiteral("forest"), QStringLiteral("woods"),
        QStringLiteral("sea"), QStringLiteral("ocean"), QStringLiteral("river"),
        QStringLiteral("lake"), QStringLiteral("island"), QStringLiteral("isle"),
        QStringLiteral("realm"), QStringLiteral("continent"), QStringLiteral("world"),
        QStringLiteral("tower"), QStringLiteral("citadel"), QStringLiteral("fortress"),
        QStringLiteral("castle"), QStringLiteral("ruins"), QStringLiteral("abyss"),
        QStringLiteral("desert"), QStringLiteral("plains"), QStringLiteral("gate"),
        QStringLiteral("bridge"), QStringLiteral("temple"), QStringLiteral("shrine"),
        QStringLiteral("cave"), QStringLiteral("cavern"), QStringLiteral("dungeon"),
        QStringLiteral("labyrinth"), QStringLiteral("domain"), QStringLiteral("sanctuary"),
        QStringLiteral("province"), QStringLiteral("region"), QStringLiteral("capital"),
        QStringLiteral("haven"), QStringLiteral("spire"), QStringLiteral("outpost"),
    };
    static const QSet<QString> kSkillWords = {
        QStringLiteral("art"), QStringLiteral("arts"), QStringLiteral("technique"),
        QStringLiteral("techniques"), QStringLiteral("skill"), QStringLiteral("skills"),
        QStringLiteral("spell"), QStringLiteral("sword"), QStringLiteral("blade"),
        QStringLiteral("palm"), QStringLiteral("fist"), QStringLiteral("step"),
        QStringLiteral("formation"), QStringLiteral("array"), QStringLiteral("dao"),
        QStringLiteral("mantra"), QStringLiteral("sutra"), QStringLiteral("scripture"),
        QStringLiteral("manual"), QStringLiteral("aura"), QStringLiteral("magic"),
        QStringLiteral("style"), QStringLiteral("stance"), QStringLiteral("strike"),
        QStringLiteral("slash"), QStringLiteral("curse"), QStringLiteral("blessing"),
        QStringLiteral("flame"), QStringLiteral("flames"), QStringLiteral("lightning"),
        QStringLiteral("thunder"), QStringLiteral("spirit"), QStringLiteral("soul"),
        QStringLiteral("core"), QStringLiteral("stage"), QStringLiteral("tier"),
        QStringLiteral("rank"), QStringLiteral("grade"), QStringLiteral("body"),
        QStringLiteral("physique"), QStringLiteral("bloodline"), QStringLiteral("eye"),
        QStringLiteral("eyes"), QStringLiteral("seal"), QStringLiteral("rune"),
        QStringLiteral("elixir"), QStringLiteral("pill"), QStringLiteral("artifact"),
        QStringLiteral("relic"), QStringLiteral("grimoire"), QStringLiteral("codex"),
    };
    static const QSet<QString> kTitleWords = {
        QStringLiteral("lord"), QStringLiteral("lady"), QStringLiteral("king"),
        QStringLiteral("queen"), QStringLiteral("emperor"), QStringLiteral("empress"),
        QStringLiteral("prince"), QStringLiteral("princess"), QStringLiteral("duke"),
        QStringLiteral("duchess"), QStringLiteral("elder"), QStringLiteral("master"),
        QStringLiteral("grandmaster"), QStringLiteral("patriarch"), QStringLiteral("matriarch"),
        QStringLiteral("sectmaster"), QStringLiteral("captain"), QStringLiteral("general"),
        QStringLiteral("commander"), QStringLiteral("chief"), QStringLiteral("saint"),
        QStringLiteral("sage"), QStringLiteral("archmage"), QStringLiteral("sir"),
        QStringLiteral("dame"), QStringLiteral("professor"), QStringLiteral("doctor"),
        QStringLiteral("marshal"), QStringLiteral("admiral"), QStringLiteral("dean"),
        QStringLiteral("overlord"), QStringLiteral("sovereign"), QStringLiteral("monarch"),
    };

    for (const QString &w : words) {
        const QString lw = w.toLower();
        if (kSectWords.contains(lw))
            return QStringLiteral("Sect / Org");
        if (kPlaceWords.contains(lw))
            return QStringLiteral("Place / Realm");
        if (kSkillWords.contains(lw))
            return QStringLiteral("Technique / Skill");
    }
    if (!words.isEmpty() && kTitleWords.contains(words.first().toLower()))
        return (words.size() >= 2) ? QStringLiteral("Character") : QStringLiteral("Title / Rank");
    return QStringLiteral("Character");
}

bool isCapitalizedWord(const QString &word) {
    if (word.size() < 2)
        return false;
    if (!word.at(0).isUpper() || !word.at(0).isLetter())
        return false;
    bool hasLower = false;
    bool allUpper = true;
    for (int i = 1; i < word.size(); ++i) {
        const QChar c = word.at(i);
        if (c.isLower()) {
            hasLower = true;
            allUpper = false;
        } else if (c.isLetter() && !c.isUpper()) {
            allUpper = false;
        }
    }
    // Skip shouting ALL-CAPS noise (>4 letters) unless short acronym? Actually in web novels
    // shouting dialogue like "STOP!" or "WHAT?!" is noisy; require mixed-case proper nouns!
    return hasLower && !allUpper;
}

QString extractSnippet(const QString &plain, int matchStart, int matchLen) {
    const int n = plain.size();
    const int leftBound = std::max(0, matchStart - 38);
    const int rightBound = std::min(n, matchStart + matchLen + 48);
    int s = leftBound;
    if (s > 0) {
        const int sp = plain.indexOf(QLatin1Char(' '), s);
        if (sp >= 0 && sp < matchStart)
            s = sp + 1;
    }
    int e = rightBound;
    if (e < n) {
        const int sp = plain.lastIndexOf(QLatin1Char(' '), e);
        if (sp > matchStart + matchLen)
            e = sp;
    }
    QString snip = plain.mid(s, std::max(0, e - s)).simplified();
    if (s > 0 && !snip.isEmpty())
        snip.prepend(QStringLiteral("…"));
    if (e < n && !snip.isEmpty())
        snip.append(QStringLiteral("…"));
    return snip;
}

QString decodeBasicHtmlEntities(const QString &in) {
    if (!in.contains(QLatin1Char('&')))
        return in;
    QString out;
    out.reserve(in.size());
    const int n = in.size();
    int i = 0;
    while (i < n) {
        if (in.at(i) == QLatin1Char('&')) {
            const int semi = in.indexOf(QLatin1Char(';'), i + 1);
            if (semi > i && semi - i <= 10) {
                const QStringView ent = QStringView(in).mid(i + 1, semi - i - 1);
                if (ent == QLatin1String("amp")) { out.append(QLatin1Char('&')); i = semi + 1; continue; }
                if (ent == QLatin1String("lt")) { out.append(QLatin1Char('<')); i = semi + 1; continue; }
                if (ent == QLatin1String("gt")) { out.append(QLatin1Char('>')); i = semi + 1; continue; }
                if (ent == QLatin1String("quot")) { out.append(QLatin1Char('"')); i = semi + 1; continue; }
                if (ent == QLatin1String("apos") || ent == QLatin1String("#39") || ent == QLatin1String("#x27")) {
                    out.append(QLatin1Char('\'')); i = semi + 1; continue;
                }
                if (ent == QLatin1String("nbsp")) { out.append(QLatin1Char(' ')); i = semi + 1; continue; }
                if (ent == QLatin1String("mdash") || ent == QLatin1String("ndash")) {
                    out.append(QChar(0x2014)); i = semi + 1; continue;
                }
                if (ent == QLatin1String("hellip")) { out.append(QStringLiteral("...")); i = semi + 1; continue; }
                if (ent == QLatin1String("ldquo") || ent == QLatin1String("rdquo")) {
                    out.append(QLatin1Char('"')); i = semi + 1; continue;
                }
                if (ent == QLatin1String("lsquo") || ent == QLatin1String("rsquo")) {
                    out.append(QLatin1Char('\'')); i = semi + 1; continue;
                }
                if (ent.startsWith(QLatin1Char('#'))) {
                    bool ok = false;
                    uint cp = 0;
                    if (ent.size() > 2 && (ent.at(1) == QLatin1Char('x') || ent.at(1) == QLatin1Char('X')))
                        cp = ent.mid(2).toUInt(&ok, 16);
                    else
                        cp = ent.mid(1).toUInt(&ok, 10);
                    if (ok && cp > 0 && cp <= 0xFFFF) {
                        out.append(QChar(static_cast<ushort>(cp)));
                        i = semi + 1;
                        continue;
                    }
                }
            }
        }
        out.append(in.at(i++));
    }
    return out;
}

} // namespace

QString EntityMemoryEngine::htmlToPlainText(const QString &html) {
    if (html.isEmpty())
        return {};
    QString out;
    out.reserve(html.size());
    const int n = html.size();
    int i = 0;
    bool prevSpace = true;

    while (i < n) {
        const QChar c = html.at(i);
        if (c == QLatin1Char('<')) {
            // Skip script/style blocks completely
            const QStringView tail = QStringView(html).mid(i, std::min(16, n - i));
            if (tail.startsWith(QLatin1String("<script"), Qt::CaseInsensitive)) {
                const int end = html.indexOf(QLatin1String("</script>"), i + 7, Qt::CaseInsensitive);
                i = (end >= 0) ? (end + 9) : n;
                continue;
            }
            if (tail.startsWith(QLatin1String("<style"), Qt::CaseInsensitive)) {
                const int end = html.indexOf(QLatin1String("</style>"), i + 6, Qt::CaseInsensitive);
                i = (end >= 0) ? (end + 8) : n;
                continue;
            }
            if (tail.startsWith(QLatin1String("<!--"))) {
                const int end = html.indexOf(QLatin1String("-->"), i + 4);
                i = (end >= 0) ? (end + 3) : n;
                continue;
            }
            // Insert newline for block-level tags so sentence boundaries stay accurate
            const bool isBlockBreak =
                tail.startsWith(QLatin1String("<p"), Qt::CaseInsensitive) ||
                tail.startsWith(QLatin1String("</p"), Qt::CaseInsensitive) ||
                tail.startsWith(QLatin1String("<br"), Qt::CaseInsensitive) ||
                tail.startsWith(QLatin1String("<div"), Qt::CaseInsensitive) ||
                tail.startsWith(QLatin1String("</div"), Qt::CaseInsensitive) ||
                tail.startsWith(QLatin1String("<h1"), Qt::CaseInsensitive) ||
                tail.startsWith(QLatin1String("<h2"), Qt::CaseInsensitive) ||
                tail.startsWith(QLatin1String("<h3"), Qt::CaseInsensitive) ||
                tail.startsWith(QLatin1String("</h"), Qt::CaseInsensitive) ||
                tail.startsWith(QLatin1String("<li"), Qt::CaseInsensitive);
            const int gt = html.indexOf(QLatin1Char('>'), i + 1);
            i = (gt >= 0) ? (gt + 1) : n;
            if (isBlockBreak) {
                if (!out.isEmpty() && out.back() != QLatin1Char('\n'))
                    out.append(QLatin1Char('\n'));
                prevSpace = true;
            } else if (!prevSpace) {
                out.append(QLatin1Char(' '));
                prevSpace = true;
            }
            continue;
        }
        if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) {
            if (!out.isEmpty() && out.back() != QLatin1Char('\n'))
                out.append(QLatin1Char('\n'));
            prevSpace = true;
            ++i;
            continue;
        }
        if (c.isSpace()) {
            if (!prevSpace) {
                out.append(QLatin1Char(' '));
                prevSpace = true;
            }
            ++i;
            continue;
        }
        out.append(c);
        prevSpace = false;
        ++i;
    }
    return decodeBasicHtmlEntities(out).trimmed();
}

QVector<EntityRecord> EntityMemoryEngine::extractFromChapters(const QVector<QPair<int, QString>> &chapters,
                                                              bool isHtml,
                                                              int maxEntities) {
    struct Accum {
        QString displayName;
        QStringList displayWords;
        int firstChapter = 0;
        int lastChapter = 0;
        int mentions = 0;
        int midSentenceMentions = 0;
        QStringList snippets;
    };

    const QSet<QString> &stop = englishStopwords();
    const QSet<QString> &conn = connectorWords();
    QHash<QString, Accum> map;

    auto recordCandidate = [&](const QStringList &words,
                               int chIdx,
                               bool startedAtSentenceBoundary,
                               const QString &plain,
                               int matchStart,
                               int matchLen) {
        if (words.isEmpty())
            return;
        // Strip leading stopwords (e.g. "The Azure Cloud" -> "Azure Cloud")
        QStringList cleaned = words;
        while (!cleaned.isEmpty() && stop.contains(cleaned.first().toLower()))
            cleaned.removeFirst();
        while (!cleaned.isEmpty() && (stop.contains(cleaned.last().toLower()) || conn.contains(cleaned.last().toLower())))
            cleaned.removeLast();
        if (cleaned.isEmpty())
            return;
        // Reject single word if stopword or too short
        if (cleaned.size() == 1) {
            const QString &w = cleaned.first();
            if (w.size() < 3 || stop.contains(w.toLower()))
                return;
        }
        const QString display = cleaned.join(QLatin1Char(' '));
        const QString key = display.toLower();

        auto it = map.find(key);
        if (it == map.end()) {
            Accum a;
            a.displayName = display;
            a.displayWords = cleaned;
            a.firstChapter = chIdx;
            a.lastChapter = chIdx;
            a.mentions = 1;
            a.midSentenceMentions = startedAtSentenceBoundary ? 0 : 1;
            a.snippets.append(extractSnippet(plain, matchStart, matchLen));
            map.insert(key, a);
        } else {
            Accum &a = it.value();
            a.firstChapter = std::min(a.firstChapter, chIdx);
            a.lastChapter = std::max(a.lastChapter, chIdx);
            a.mentions += 1;
            if (!startedAtSentenceBoundary)
                a.midSentenceMentions += 1;
            if (a.snippets.size() < 2) {
                const QString snip = extractSnippet(plain, matchStart, matchLen);
                if (!snip.isEmpty() && !a.snippets.contains(snip))
                    a.snippets.append(snip);
            }
        }
    };

    struct Token {
        QString text;
        int start = 0;
        int len = 0;
        bool atSentenceStart = false;
        bool followedByHardBreak = false;
    };

    for (const auto &chPair : chapters) {
        const int chIdx = chPair.first;
        const QString plain = isHtml ? htmlToPlainText(chPair.second) : chPair.second;
        if (plain.isEmpty())
            continue;

        // Single-pass tokenizer preserving exact offsets & sentence boundaries
        QVector<Token> tokens;
        tokens.reserve(plain.size() / 6);

        const int n = plain.size();
        int i = 0;
        bool sentenceStart = true;

        while (i < n) {
            const QChar c = plain.at(i);
            if (c.isLetter()) {
                const int start = i;
                while (i < n && (plain.at(i).isLetter() ||
                                 ((plain.at(i) == QLatin1Char('-') || plain.at(i) == QLatin1Char('\'') || plain.at(i) == QChar(0x2019)) &&
                                  i + 1 < n && plain.at(i + 1).isLetter()))) {
                    ++i;
                }
                QString tok = plain.mid(start, i - start);
                // Trim possessive 's
                if (tok.endsWith(QLatin1String("'s")) || tok.endsWith(QStringLiteral("\u2019s")))
                    tok.chop(2);
                // Inspect punctuation immediately following the token
                bool hardBreak = false;
                int j = i;
                while (j < n && !plain.at(j).isLetter()) {
                    const QChar p = plain.at(j);
                    if (p == QLatin1Char('.') || p == QLatin1Char('!') || p == QLatin1Char('?') ||
                        p == QLatin1Char('\n') || p == QLatin1Char(';') || p == QLatin1Char(':') ||
                        p == QLatin1Char(',') || p == QChar(0x2014) || p == QLatin1Char('(') ||
                        p == QLatin1Char(')') || p == QLatin1Char('"') || p == QChar(0x201C) ||
                        p == QChar(0x201D)) {
                        hardBreak = true;
                        break;
                    }
                    if (!p.isSpace())
                        break;
                    ++j;
                }
                if (!tok.isEmpty()) {
                    tokens.append(Token{tok, start, static_cast<int>(tok.size()), sentenceStart, hardBreak});
                    sentenceStart = false;
                }
            } else {
                if (c == QLatin1Char('.') || c == QLatin1Char('!') || c == QLatin1Char('?') ||
                    c == QLatin1Char('\n') || c == QLatin1Char(':') || c == QLatin1Char('"') ||
                    c == QChar(0x201C) || c == QChar(0x201D)) {
                    sentenceStart = true;
                }
                ++i;
            }
        }

        // Greedy proper-noun phrase grouping (up to 4 capitalized words, allowing internal "of"/"the")
        const int tCount = tokens.size();
        for (int t = 0; t < tCount; ++t) {
            if (!isCapitalizedWord(tokens.at(t).text))
                continue;
            const bool startedSent = tokens.at(t).atSentenceStart;
            const int phraseStart = tokens.at(t).start;
            QStringList phrase;
            phrase.append(tokens.at(t).text);
            int phraseEnd = tokens.at(t).start + tokens.at(t).len;

            int k = t;
            while (phrase.size() < 4 && !tokens.at(k).followedByHardBreak && k + 1 < tCount) {
                const Token &nxt = tokens.at(k + 1);
                if (isCapitalizedWord(nxt.text)) {
                    phrase.append(nxt.text);
                    phraseEnd = nxt.start + nxt.len;
                    ++k;
                } else if (conn.contains(nxt.text.toLower()) && !nxt.followedByHardBreak &&
                           k + 2 < tCount && isCapitalizedWord(tokens.at(k + 2).text) &&
                           phrase.size() + 2 <= 4) {
                    phrase.append(nxt.text.toLower());
                    phrase.append(tokens.at(k + 2).text);
                    phraseEnd = tokens.at(k + 2).start + tokens.at(k + 2).len;
                    k += 2;
                } else {
                    break;
                }
            }

            recordCandidate(phrase, chIdx, startedSent, plain, phraseStart, phraseEnd - phraseStart);
            t = k;
        }
    }

    QVector<EntityRecord> out;
    out.reserve(map.size());
    for (auto it = map.cbegin(); it != map.cend(); ++it) {
        const Accum &a = it.value();
        const bool multiWord = a.displayWords.size() >= 2;
        // Filter out weak single-word sentence-start noise:
        // Keep if multi-word OR appears mid-sentence OR mentioned >= 2 times!
        if (!multiWord && a.midSentenceMentions == 0 && a.mentions < 2)
            continue;
        // For single-word entities in large scans, require either mid-sentence appearance or >= 2 mentions
        if (!multiWord && a.mentions == 1 && chapters.size() >= 3)
            continue;

        EntityRecord rec;
        rec.name = a.displayName;
        rec.category = classifyEntity(a.displayWords);
        rec.firstChapter = a.firstChapter;
        rec.lastChapter = a.lastChapter;
        rec.mentions = a.mentions;
        rec.snippets = a.snippets;
        out.append(rec);
    }

    // Score & rank deterministically: recurring & multi-chapter domain terms rise to the top!
    std::sort(out.begin(), out.end(), [](const EntityRecord &a, const EntityRecord &b) {
        auto score = [](const EntityRecord &r) -> double {
            const double chSpan = static_cast<double>(std::max(0, r.lastChapter - r.firstChapter));
            const double multiBonus = r.name.contains(QLatin1Char(' ')) ? 2.5 : 0.0;
            const double domainBonus = (r.category != QLatin1String("Character")) ? 1.5 : 0.0;
            return static_cast<double>(r.mentions) * 2.0 + chSpan * 1.2 + multiBonus + domainBonus;
        };
        const double sa = score(a);
        const double sb = score(b);
        if (std::fabs(sa - sb) > 0.01)
            return sa > sb;
        if (a.mentions != b.mentions)
            return a.mentions > b.mentions;
        if (a.firstChapter != b.firstChapter)
            return a.firstChapter < b.firstChapter;
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });

    if (maxEntities > 0 && out.size() > maxEntities)
        out.resize(maxEntities);
    return out;
}

QVector<ChapterIllustration> EntityMemoryEngine::extractIllustrations(const QString &html, int chapterIndex) {
    QVector<ChapterIllustration> out;
    if (html.isEmpty())
        return out;

    QSet<QString> seenSrc;
    const int n = html.size();
    int pos = 0;

    auto extractAttr = [](const QStringView tag, const QLatin1String attrName) -> QString {
        int i = 0;
        const int len = tag.size();
        while (i < len) {
            while (i < len && !tag.at(i).isLetter() && tag.at(i) != QLatin1Char('-') && tag.at(i) != QLatin1Char('_'))
                ++i;
            const int kStart = i;
            while (i < len && (tag.at(i).isLetterOrNumber() || tag.at(i) == QLatin1Char('-') || tag.at(i) == QLatin1Char('_')))
                ++i;
            const QStringView key = tag.mid(kStart, i - kStart);
            while (i < len && tag.at(i).isSpace())
                ++i;
            QString val;
            if (i < len && tag.at(i) == QLatin1Char('=')) {
                ++i;
                while (i < len && tag.at(i).isSpace())
                    ++i;
                if (i < len && (tag.at(i) == QLatin1Char('"') || tag.at(i) == QLatin1Char('\''))) {
                    const QChar q = tag.at(i++);
                    const int vStart = i;
                    while (i < len && tag.at(i) != q)
                        ++i;
                    val = tag.mid(vStart, i - vStart).toString();
                    if (i < len)
                        ++i;
                } else {
                    const int vStart = i;
                    while (i < len && !tag.at(i).isSpace() && tag.at(i) != QLatin1Char('>') && tag.at(i) != QLatin1Char('/'))
                        ++i;
                    val = tag.mid(vStart, i - vStart).toString();
                }
            }
            if (key.compare(attrName, Qt::CaseInsensitive) == 0)
                return decodeBasicHtmlEntities(val).trimmed();
        }
        return {};
    };

    while (pos < n) {
        const int idx = html.indexOf(QLatin1String("<img"), pos, Qt::CaseInsensitive);
        if (idx < 0)
            break;
        if (idx + 4 < n && html.at(idx + 4).isLetterOrNumber()) {
            pos = idx + 4;
            continue;
        }
        // Find closing '>' ignoring quoted attribute values
        int gt = idx + 4;
        QChar quote;
        while (gt < n) {
            const QChar ch = html.at(gt);
            if (!quote.isNull()) {
                if (ch == quote)
                    quote = QChar();
            } else {
                if (ch == QLatin1Char('"') || ch == QLatin1Char('\''))
                    quote = ch;
                else if (ch == QLatin1Char('>'))
                    break;
            }
            ++gt;
        }
        if (gt >= n)
            break;
        const QStringView tagView = QStringView(html).mid(idx + 4, gt - (idx + 4));
        pos = gt + 1;

        QString src = extractAttr(tagView, QLatin1String("data-src"));
        if (src.isEmpty())
            src = extractAttr(tagView, QLatin1String("data-lazy-src"));
        if (src.isEmpty())
            src = extractAttr(tagView, QLatin1String("src"));
        if (src.isEmpty())
            continue;
        // Skip tiny SVG/spacer placeholders
        if (src.startsWith(QLatin1String("data:image/svg"), Qt::CaseInsensitive))
            continue;
        if (seenSrc.contains(src))
            continue;
        seenSrc.insert(src);

        ChapterIllustration ill;
        ill.src = src;
        ill.alt = extractAttr(tagView, QLatin1String("alt"));
        ill.chapterIndex = chapterIndex;
        out.append(ill);
    }
    return out;
}

QString EntityMemoryEngine::manualNotesFilePath(const QString &bookKey) {
    const QString dir = CalibreConfigStore::configDir() + QStringLiteral("/entity_notes");
    QDir().mkpath(dir);
    return dir + QLatin1Char('/') + sanitizeNoteKey(bookKey) + QStringLiteral(".json");
}

QVector<ManualQuickNote> EntityMemoryEngine::loadManualNotes(const QString &bookKey) {
    QVector<ManualQuickNote> out;
    if (bookKey.isEmpty())
        return out;
    QFile f(manualNotesFilePath(bookKey));
    if (!f.open(QIODevice::ReadOnly))
        return out;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    for (const QJsonValue &v : root.value(QStringLiteral("notes")).toArray()) {
        const QJsonObject o = v.toObject();
        ManualQuickNote n;
        n.id = o.value(QStringLiteral("id")).toString();
        n.label = o.value(QStringLiteral("label")).toString();
        n.note = o.value(QStringLiteral("note")).toString();
        n.chapterIndex = o.value(QStringLiteral("chapterIndex")).toInt(0);
        n.createdEpochMs = static_cast<qint64>(o.value(QStringLiteral("createdEpochMs")).toDouble(0));
        if (!n.id.isEmpty() && (!n.label.isEmpty() || !n.note.isEmpty()))
            out.append(n);
    }
    return out;
}

bool EntityMemoryEngine::saveManualNotes(const QString &bookKey, const QVector<ManualQuickNote> &notes) {
    if (bookKey.isEmpty())
        return false;
    QJsonArray arr;
    for (const auto &n : notes) {
        QJsonObject o;
        o.insert(QStringLiteral("id"), n.id);
        o.insert(QStringLiteral("label"), n.label);
        o.insert(QStringLiteral("note"), n.note);
        o.insert(QStringLiteral("chapterIndex"), n.chapterIndex);
        o.insert(QStringLiteral("createdEpochMs"), static_cast<double>(n.createdEpochMs));
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("notes"), arr);
    QSaveFile f(manualNotesFilePath(bookKey));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    return f.write(payload) == payload.size() && f.commit();
}

bool EntityMemoryEngine::addManualNote(const QString &bookKey, const ManualQuickNote &note) {
    if (bookKey.isEmpty() || note.id.isEmpty())
        return false;
    QVector<ManualQuickNote> all = loadManualNotes(bookKey);
    all.prepend(note);
    return saveManualNotes(bookKey, all);
}

bool EntityMemoryEngine::removeManualNote(const QString &bookKey, const QString &noteId) {
    if (bookKey.isEmpty() || noteId.isEmpty())
        return false;
    QVector<ManualQuickNote> all = loadManualNotes(bookKey);
    QVector<ManualQuickNote> next;
    next.reserve(all.size());
    for (const auto &n : all) {
        if (n.id != noteId)
            next.append(n);
    }
    return saveManualNotes(bookKey, next);
}

bool EntityMemoryEngine::migrateManualNotes(const QString &oldBookKey, const QString &newBookKey) {
    if (oldBookKey.isEmpty() || newBookKey.isEmpty() || oldBookKey == newBookKey)
        return false;
    const QVector<ManualQuickNote> oldNotes = loadManualNotes(oldBookKey);
    if (oldNotes.isEmpty())
        return true;
    QVector<ManualQuickNote> destNotes = loadManualNotes(newBookKey);
    QSet<QString> existingIds;
    for (const auto &n : destNotes)
        existingIds.insert(n.id);
    for (const auto &n : oldNotes) {
        if (!existingIds.contains(n.id))
            destNotes.append(n);
    }
    return saveManualNotes(newBookKey, destNotes);
}

} // namespace duoread
