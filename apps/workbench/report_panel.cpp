#include "report_panel.hpp"
#include "comparison_panel.hpp"
#include "instrument_panel.hpp"
#include "main_window.hpp"
#include "scene_view.hpp"

#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QTextBrowser>
#include <QUrlQuery>
#include <QUuid>
#include <QVBoxLayout>

#include <wb/session/study_session.hpp>

namespace wb::ui {
namespace {
using namespace model;
QString q(const std::string& value) {
    return QString::fromStdString(value);
}
std::string unique_id() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}
QString html(const std::string& value) {
    return q(value).toHtmlEscaped().replace("\n", "<br>");
}
QString link(const std::string& report, const std::string& obs) {
    QUrl url("study:/observation");
    QUrlQuery keys;
    keys.addQueryItem("report", q(report));
    keys.addQueryItem("id", q(obs));
    url.setQuery(keys);
    return url.toString(QUrl::FullyEncoded).toHtmlEscaped();
}
} // namespace

struct ReportPanel::Impl {
    ReportPanel* owner;
    MainWindow& window;
    QTabWidget* pages;
    QLineEdit* title;
    QPlainTextEdit *observed, *interpretation, *next;
    QLabel *staged, *message;
    QTextBrowser *library, *detail;
    std::vector<Observation> draft;
    std::vector<AcceptedSnapshot> draft_sources;
    Impl(ReportPanel* panel, MainWindow& app) : owner(panel), window(app) {
        auto* layout = new QVBoxLayout(owner);
        layout->setContentsMargins(8, 8, 8, 8);
        pages = new QTabWidget(owner);
        layout->addWidget(pages);
        auto* write = new QWidget(pages);
        auto* form = new QVBoxLayout(write);
        title = new QLineEdit(write);
        title->setObjectName("reportTitle");
        auto* title_label = new QLabel("Report title", write);
        title_label->setBuddy(title);
        form->addWidget(title_label);
        form->addWidget(title);
        auto input = [&](const char* label, const char* name) {
            auto* text = new QPlainTextEdit(write);
            text->setObjectName(name);
            text->setMinimumHeight(48);
            text->setMaximumHeight(82);
            auto* caption = new QLabel(label, write);
            caption->setBuddy(text);
            form->addWidget(caption);
            form->addWidget(text);
            return text;
        };
        observed = input("Observation", "reportObservation");
        interpretation = input("Possible explanation", "reportExplanation");
        next = input("Next check", "reportNextCheck");
        auto* add = new QPushButton("Add observation", write);
        add->setObjectName("appendObservation");
        form->addWidget(add);
        staged = new QLabel(write);
        form->addWidget(staged);
        staged->hide();
        auto* save = new QPushButton("Save report", write);
        save->setObjectName("saveReport");
        form->addWidget(save);
        form->addStretch(1);
        auto* scroll = new QScrollArea(pages);
        scroll->setWidgetResizable(true);
        scroll->setWidget(write);
        pages->addTab(scroll, "Write");
        auto* read = new QWidget(pages);
        auto* stack = new QVBoxLayout(read);
        library = new QTextBrowser(read);
        library->setObjectName("savedObservationLinks");
        library->setAccessibleName("Saved observation links");
        library->setOpenLinks(false);
        stack->addWidget(library, 1);
        detail = new QTextBrowser(read);
        detail->setObjectName("reportEvidence");
        stack->addWidget(detail, 2);
        pages->addTab(read, "Saved");
        message = new QLabel(owner);
        message->setWordWrap(true);
        message->hide();
        layout->addWidget(message);
        auto handle = [this](auto fn) {
            try {
                fn();
                message->hide();
            } catch (const std::exception& e) {
                message->setText(QString::fromUtf8(e.what()));
                message->show();
                window.set_status(message->text());
            }
        };
        QObject::connect(add, &QPushButton::clicked, owner,
                         [this, handle] { handle([&] { append(); }); });
        QObject::connect(save, &QPushButton::clicked, owner,
                         [this, handle] { handle([&] { save_report(); }); });
        QObject::connect(
            library, &QTextBrowser::anchorClicked, owner, [this, handle](const QUrl& url) {
                handle([&] {
                    const QUrlQuery keys(url);
                    owner->open_observation(
                        keys.queryItemValue("report", QUrl::FullyDecoded).toStdString(),
                        keys.queryItemValue("id", QUrl::FullyDecoded).toStdString());
                });
            });
        refresh();
    }
    void refresh() {
        QString markup;
        for (const auto& id : window.study().reports()) {
            const auto report = window.study().report(id);
            markup += "<p><b>" + html(report.title) + "</b><br>";
            for (const auto& entry : report.observations) {
                const auto full = q(entry.observed).simplified();
                const auto label = (full.size() > 100 ? full.left(99) + "…" : full).toHtmlEscaped();
                markup += "<a href=\"" + link(report.id, entry.id) + "\">" + label + "</a><br>";
            }
            markup += "</p>";
        }
        library->setHtml(markup.isEmpty() ? "<p>No saved observations.</p>" : markup);
    }
    void append() {
        const auto obs = observed->toPlainText().trimmed();
        const auto why = interpretation->toPlainText().trimmed(),
                   check = next->toPlainText().trimmed();
        if (obs.isEmpty() || why.isEmpty() || check.isEmpty())
            throw std::invalid_argument(
                "Enter the observation, possible explanation and next check.");
        auto bookmark = window.comparison().bookmark();
        const auto sample = window.instruments().selected_sample();
        bookmark.sample = sample ? std::optional<SampleId>(sample->id) : std::nullopt;
        bookmark.validate();
        draft.push_back({unique_id(), obs.toStdString(), why.toStdString(), check.toStdString(),
                         std::move(bookmark)});
        draft_sources.push_back(window.left_view().snapshot());
        draft_sources.push_back(window.right_view().snapshot());
        observed->clear();
        interpretation->clear();
        next->clear();
        staged->setText(QString("%1 observation(s) in draft").arg(draft.size()));
        staged->show();
    }
    void save_report() {
        const auto name = title->text().trimmed();
        if (name.isEmpty())
            throw std::invalid_argument("Enter a report title.");
        if (draft.empty() || !observed->toPlainText().trimmed().isEmpty() ||
            !interpretation->toPlainText().trimmed().isEmpty() ||
            !next->toPlainText().trimmed().isEmpty())
            append();
        const DevelopmentReport report{unique_id(), name.toStdString(), draft};
        window.study().save_report(report, draft_sources);
        draft.clear();
        draft_sources.clear();
        title->clear();
        staged->hide();
        refresh();
        owner->open_observation(report.id, report.observations.back().id);
    }
};

ReportPanel::ReportPanel(MainWindow& window, QWidget* parent)
    : QWidget(parent), impl_(std::make_unique<Impl>(this, window)) {}
ReportPanel::~ReportPanel() = default;
void ReportPanel::open_observation(const std::string& report_id,
                                   const std::string& observation_id) {
    auto& w = impl_->window;
    const auto evidence = w.study().reopen_observation(report_id, observation_id);
    const auto& observation = evidence.observation;
    const auto report = w.study().report(report_id);
    // A pinned sample may come from a third step that is absent from both plotted series.
    if (evidence.sample && evidence.sample->source != evidence.left->key &&
        evidence.sample->source != evidence.right->key) {
        try {
            (void)w.study().resolve(evidence.sample->source);
        } catch (const std::exception& e) {
            throw std::runtime_error("Sample " + evidence.sample->id.value() + " / " +
                                     evidence.sample->source.run_id.value() + " / step " +
                                     std::to_string(evidence.sample->source.accepted_step) + ": " +
                                     e.what());
        }
    }
    w.comparison().apply_bookmark(observation.bookmark);
    w.instruments().restore_sample(evidence.sample);
    QString text = "<h3>" + html(report.title) + "</h3>";
    for (const auto& entry : {std::pair{"Observation", observation.observed},
                              {"Possible explanation", observation.interpretation},
                              {"Next check", observation.next_check}})
        text += "<p><b>" + QString(entry.first) + "</b><br>" + html(entry.second) + "</p>";
    if (evidence.sample) {
        const auto& sample = *evidence.sample;
        const auto reading = sample.mean
                                 ? QString("Mean %1 [%2]")
                                       .arg(QString::number(*sample.mean, 'g', 12), q(sample.units))
                                 : QString("No sample");
        text += "<p><b>Selected sample</b><br>" + reading.toHtmlEscaped() + " · " +
                QString::number(sample.occupied_volume.si_value(), 'g', 10) + " m³<br>" +
                html(sample.id.value()) + "</p>";
    }
    for (const auto& snap : {evidence.left, evidence.right})
        text += "<p>" + html(snap->key.run_id.value()) + " · step " +
                QString::number(snap->key.accepted_step) + " · " +
                QString::number(snap->time.si_value(), 'g', 10) + " s</p>";
    impl_->detail->setHtml(text);
    impl_->pages->setCurrentIndex(1);
    impl_->message->hide();
    w.show_report_context(w.study().run(evidence.left->key.run_id),
                          w.study().run(evidence.right->key.run_id));
    w.set_status("Opened saved observation");
}
} // namespace wb::ui
