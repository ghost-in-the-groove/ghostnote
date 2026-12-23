// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/result.hpp>

#include "failure_text.hpp"
#include <QCoreApplication>
#include <QtLogging>

namespace ghostnote::app {

namespace {

struct Failures {
    Q_DECLARE_TR_FUNCTIONS(ghostnote::app::Failures)
};

QString utf8(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

} // namespace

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
