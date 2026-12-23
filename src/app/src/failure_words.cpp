// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/result.hpp>

#include "failure_text.hpp"
#include <QCoreApplication>
#include <QtLogging>

#include <cstddef>
#include <string>
#include <vector>

namespace ghostnote::app {

namespace {

struct Failures {
    Q_DECLARE_TR_FUNCTIONS(ghostnote::app::Failures)
};

QString utf8(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

constexpr const char* kLossContext = "ghostnote::app::Losses";

std::string lossWords(std::string_view source) {
    return QCoreApplication::translate(kLossContext, std::string(source).c_str()).toStdString();
}

// The values of `loss` as the player reads them: those that are words of the
// program (a bus, a kind of instrument, a field of a file) translated, the rest
// as they are, as a name or a number must stay.
std::vector<std::string> lossArgs(const core::Loss& loss) {
    std::vector<std::string> args = loss.args;
    if (loss.what == "{} effects dropped" || loss.what == "{} instrument read back as {}") {
        for (std::string& arg : args) {
            arg = lossWords(arg);
        }
    } else if (loss.what == "a file's {} longer than {} bytes cut" && !args.empty()) {
        args.front() = lossWords(args.front());
    } else if (loss.what == "{} lines with no blank line between read as staves of {} lines" &&
               args.size() == 2) {
        // "6 and 4": the sizes of the staves.
        std::string& sizes = args.back();
        if (const std::size_t at = sizes.rfind(" and "); at != std::string::npos) {
            sizes.replace(at, 5, " " + lossWords("and") + " ");
        }
    }
    return args;
}

} // namespace

QString lossText(const core::Loss& loss) {
    QString text;
    if (!loss.who.empty()) {
        text = utf8(loss.who) + QStringLiteral(": ");
    }
    text += utf8(core::fillPhrase(lossWords(loss.what), lossArgs(loss)));
    const core::LossWhere where = core::whereOf(loss);
    if (!where.phrase.empty()) {
        text += utf8(core::fillPhrase(lossWords(where.phrase), where.args));
    }
    return text;
}

QStringList lossTexts(std::span<const core::Loss> losses) {
    QStringList texts;
    texts.reserve(static_cast<qsizetype>(losses.size()));
    for (const core::Loss& loss : losses) {
        texts.append(lossText(loss));
    }
    return texts;
}

QString failureText(const io::FormatError& failure) {
    qInfo("%s", failure.message.c_str());
    switch (failure.problem) {
    case io::FormatProblem::Unreadable:
        return Failures::tr("the file could not be read");
    case io::FormatProblem::UnknownType:
        return Failures::tr("Ghostnote does not open this kind of file");
    case io::FormatProblem::Newer:
        return Failures::tr("a newer version of Ghostnote made this file");
    case io::FormatProblem::NoTablature:
        return Failures::tr("no tablature found: a block of four to eight lines of dashes and "
                            "frets is needed");
    case io::FormatProblem::Damaged:
        break;
    }
    return Failures::tr("the file is damaged or is not what its name says (%1)")
        .arg(QString::fromStdString(failure.message));
}

QString failureText(Attempt attempt, std::string_view words) {
    switch (attempt) {
    case Attempt::ReadFile:
        return Failures::tr("The file could not be read (%1).").arg(utf8(words));
    case Attempt::SaveFile:
        return Failures::tr("The file could not be saved (%1).").arg(utf8(words));
    case Attempt::DeleteFile:
        return Failures::tr("The file could not be deleted (%1).").arg(utf8(words));
    case Attempt::OpenInput:
        return Failures::tr("The sound input could not be opened (%1).").arg(utf8(words));
    }
    return utf8(words);
}

QString failureText(core::PersonalLibraryError error, const QString& name, std::string_view words) {
    using Error = core::PersonalLibraryError;
    switch (error) {
    case Error::EmptyName:
        return Failures::tr("A name is needed.");
    case Error::DuplicateName:
        return Failures::tr("The name \"%1\" is taken.").arg(name);
    case Error::ConfirmationRequired:
        return Failures::tr("\"%1\" is there already. Confirm to replace it.").arg(name);
    case Error::BuiltInReadOnly:
        return Failures::tr("What comes with Ghostnote cannot be changed: duplicate it, or choose "
                            "another name.");
    case Error::NotFound:
        return Failures::tr("It is not in the library any more.");
    case Error::None:
    case Error::InvalidEntry:
        break;
    }
    return Failures::tr("That could not be done (%1).").arg(utf8(words));
}

} // namespace ghostnote::app
