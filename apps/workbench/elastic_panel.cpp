#include "elastic_panel.hpp"
#include "scene_view.hpp"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSaveFile>
#include <QTimer>
#include <QVBoxLayout>
#include <future>
#include <map>
#include <set>
#include <wb/session/study_session.hpp>

namespace wb::ui {
using namespace model;
using namespace analysis;
namespace {
QString n(double x) {
    return QString::number(x, 'g', 9);
}
class SpecimenDrawing final : public QWidget {
  public:
    SpecimenDrawing() {
        setMinimumHeight(225);
        setAccessibleName("Specimen deformation and force–extension curve");
    }
    void set_solution(const ElasticSolution* value) {
        sol = value;
        edges.clear();
        if (sol) {
            const auto& g = sol->inputs.grid;
            std::map<CellIndex, size_t> nodes;
            for (size_t i = 0; i < sol->nodes.size(); ++i) {
                auto local = g.local(sol->nodes[i].position_m);
                CellIndex at{};
                for (size_t a = 0; a < 3; ++a)
                    at[a] = static_cast<size_t>(std::llround(local[a] / g.spacing[a]));
                nodes.emplace(at, i);
            }
            std::set<std::pair<size_t, size_t>> unique;
            for (size_t z = 0; z < g.shape[2]; ++z)
                for (size_t y = 0; y < g.shape[1]; ++y)
                    for (size_t x = 0; x < g.shape[0]; ++x) {
                        if (!sol->inputs.occupied_cells[g.offset({x, y, z})])
                            continue;
                        for (unsigned corner = 0; corner < 8; ++corner)
                            for (unsigned axis = 0; axis < 3; ++axis) {
                                if (corner & (1u << axis))
                                    continue;
                                CellIndex a{x + (corner & 1), y + ((corner >> 1) & 1),
                                            z + ((corner >> 2) & 1)},
                                    b = a;
                                ++b[axis];
                                auto i = nodes.at(a), j = nodes.at(b);
                                unique.emplace(std::min(i, j), std::max(i, j));
                            }
                    }
            edges.assign(unique.begin(), unique.end());
        }
        update();
    }
    void set_factor(double v) {
        factor = v;
        update();
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor("#f6f9f9"));
        p.setRenderHint(QPainter::Antialiasing);
        if (!sol) {
            p.drawText(rect(), Qt::AlignCenter, "Run a specimen to see its displacement.");
            return;
        }
        auto projected = [&](size_t i, double f) {
            auto world = sol->nodes[i].position_m;
            for (size_t a = 0; a < 3; ++a)
                world[a] += f * sol->nodes[i].displacement_m[a];
            auto q = sol->inputs.grid.local(world);
            return QPointF(q[0] + 0.45 * q[1], -q[2] - 0.35 * q[1]);
        };
        double xmin = std::numeric_limits<double>::infinity(), ymin = xmin, xmax = -xmin,
               ymax = -xmin;
        for (size_t i = 0; i < sol->nodes.size(); ++i)
            for (double f : {0., factor}) {
                auto q = projected(i, f);
                xmin = std::min(xmin, q.x());
                xmax = std::max(xmax, q.x());
                ymin = std::min(ymin, q.y());
                ymax = std::max(ymax, q.y());
            }
        auto area = QRectF(10, 16, width() - 20, height() * .42);
        auto k = std::min(area.width() / std::max(1e-15, xmax - xmin),
                          area.height() / std::max(1e-15, ymax - ymin));
        auto map = [&](size_t i, double f) {
            return area.center() +
                   (projected(i, f) - QPointF((xmin + xmax) / 2, (ymin + ymax) / 2)) * k;
        };
        for (double f : {0., factor}) {
            p.setPen(QPen(f == 0 ? QColor("#98a6a8") : QColor("#176875"), f == 0 ? 1. : 1.25));
            for (const auto& [a, b] : edges)
                p.drawLine(map(a, f), map(b, f));
        }
        const QRectF axis(40, height() * .62, width() - 57, height() * .25);
        p.setPen(QColor("#687a7d"));
        p.drawLine(axis.bottomLeft(), axis.bottomRight());
        p.drawLine(axis.bottomLeft(), axis.topLeft());
        const auto& curve = sol->reaction_curve;
        double fx = 0, fy = 0;
        for (auto& q : curve) {
            fx = std::max(fx, std::abs(q.extension.si_value()));
            fy = std::max(fy, std::abs(q.right_reaction.si_value()));
        }
        p.drawText(3, axis.top() + 4, "N");
        p.drawText(8, axis.bottom(), "0");
        p.drawText(axis.left(), height() - 5,
                   QString("Extension (mm)   0 to %1").arg(n(fx * 1000)));
        if (fx > 0 && fy > 0) {
            QPainterPath path;
            for (size_t i = 0; i < curve.size(); ++i) {
                auto v = QPointF(
                    axis.left() + axis.width() * std::abs(curve[i].extension.si_value()) / fx,
                    axis.bottom() -
                        axis.height() * std::abs(curve[i].right_reaction.si_value()) / fy);
                if (i == 0)
                    path.moveTo(v);
                else
                    path.lineTo(v);
            }
            p.setPen(QPen(QColor("#176875"), 2));
            p.drawPath(path);
            p.drawText(axis.topLeft() + QPointF(5, -3),
                       n(curve.back().right_reaction.si_value()) + " N");
        } else {
            p.drawEllipse(axis.bottomLeft(), 2, 2);
        }
    }

  private:
    const ElasticSolution* sol{};
    double factor = 30;
    std::vector<std::pair<size_t, size_t>> edges;
};
} // namespace
struct ElasticPanel::Impl {
    session::StudySession& study;
    SceneView& left;
    SceneView& right;
    QComboBox* fixture{};
    QDoubleSpinBox *extension{}, *modulus{}, *magnification{};
    QLabel* readout{};
    QPushButton* run{};
    SpecimenDrawing* drawing{};
    std::future<ElasticResult> future;
    std::optional<ElasticResult> result;
    Impl(session::StudySession& s, SceneView& l, SceneView& r) : study(s), left(l), right(r) {}
    ElasticTestSpec spec() const {
        const auto ext = Length::from_si(extension->value() * 1e-3);
        if (fixture->currentIndex() >= 3) {
            const auto d = (fixture->currentIndex() == 3 ? left : right).snapshot();
            if (!d)
                throw std::invalid_argument("Select an accepted cast step first.");
            return study.elastic_specimen(d->key, ext, modulus->value());
        }
        auto s = reference_bar();
        s.right_displacement = ext;
        if (modulus->value() != 1) {
            s.material.young_modulus.value = s.material.young_modulus.value * modulus->value();
            s.material.young_modulus.source =
                "Assigned reference-bar multiplier " + std::to_string(modulus->value());
            s.material.id = MaterialRevisionId{s.material.id.value() + "-factor-" +
                                               std::to_string(modulus->value())};
        }
        if (fixture->currentIndex() == 1)
            s.left_displacement = ext;
        if (fixture->currentIndex() == 2) {
            s.grid.shape = {10, 5, 5};
            s.occupancy.assign(s.grid.cell_count(), 0.);
            for (size_t x = 0; x < 10; ++x)
                for (size_t y = 0; y < 2; ++y)
                    for (size_t z = 0; z < 2; ++z)
                        s.occupancy[s.grid.offset({x, y, z})] = 1.;
            s.occupancy[s.grid.offset({4, 3, 3})] = 1.;
        }
        return s;
    }
    void show() {
        if (!result || !result->solution) {
            drawing->set_solution(nullptr);
            readout->setText(result ? QString::fromStdString(result->diagnostic)
                                    : "Waiting for a test.");
            return;
        }
        const auto& sol = *result->solution;
        readout->setText(
            QString("Left %1 N · right %2 N\nAxial stiffness %3 N/m\nStrain energy %4 J · %5 "
                    "degrees of freedom\n%6 · %7")
                .arg(n(sol.left_reaction.si_value()), n(sol.right_reaction.si_value()),
                     sol.axial_stiffness_n_per_m ? n(*sol.axial_stiffness_n_per_m) : "undefined",
                     n(sol.strain_energy_joules))
                .arg(sol.degrees_of_freedom)
                .arg(QString::fromStdString(sol.backend_version),
                     QString::fromStdString(sol.inputs.material_revision.value())));
        drawing->set_solution(&sol);
    }
};
ElasticPanel::ElasticPanel(session::StudySession& st, SceneView& left, SceneView& right,
                           QWidget* parent)
    : QWidget(parent), impl_(std::make_unique<Impl>(st, left, right)) {
    auto& p = *impl_;
    auto* layout = new QVBoxLayout(this);
    auto* title = new QLabel("Elastic load frame");
    title->setObjectName("panelTitle");
    layout->addWidget(title);
    p.fixture = new QComboBox;
    p.fixture->setObjectName("elasticFixture");
    p.fixture->addItems({"Uniform reference bar", "Rigid translation", "Detached component",
                         "Baseline cast", "Development cast"});
    layout->addWidget(p.fixture);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto input = [form](QString name, QString unit, double lo, double hi, double value) {
        auto* v = new QDoubleSpinBox;
        v->setDecimals(4);
        v->setRange(lo, hi);
        v->setSuffix(unit);
        v->setValue(value);
        form->addRow(name, v);
        return v;
    };
    p.extension = input("End displacement", " mm", .0001, 1., .1);
    p.modulus = input("Modulus factor", " ×", .01, 10, 1);
    p.magnification = input("Display magnification", " ×", 1, 100, 30);
    p.magnification->setObjectName("deformationMagnification");
    p.run = new QPushButton("Run load test");
    p.run->setObjectName("runElastic");
    layout->addWidget(p.run);
    p.readout = new QLabel("Choose a specimen and run the load test.");
    p.readout->setObjectName("elasticReading");
    p.readout->setWordWrap(true);
    p.readout->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(p.readout);
    p.drawing = new SpecimenDrawing;
    layout->addWidget(p.drawing, 1);
    auto* legend = new QLabel("Gray · original mesh    Teal · displayed displacement");
    legend->setWordWrap(true);
    layout->addWidget(legend);
    auto* save = new QPushButton("Export force–extension CSV");
    layout->addWidget(save);
    auto* timer = new QTimer(this);
    timer->setInterval(25);
    connect(p.run, &QPushButton::clicked, this, [&p, timer] {
        try {
            auto s = p.spec();
            p.drawing->set_solution(nullptr);
            p.result.reset();
            p.readout->setText("Solving the selected specimen…");
            p.run->setEnabled(false);
            p.future = std::async(std::launch::async,
                                  [s = std::move(s)] { return evaluate_elasticity(s); });
            timer->start();
        } catch (const std::exception& e) {
            p.drawing->set_solution(nullptr);
            p.result.reset();
            p.readout->setText(e.what());
            p.run->setEnabled(true);
        }
    });
    connect(timer, &QTimer::timeout, this, [&p, timer] {
        if (p.future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        timer->stop();
        p.run->setEnabled(true);
        try {
            p.result = p.future.get();
            p.show();
        } catch (const std::exception& e) {
            p.drawing->set_solution(nullptr);
            p.result.reset();
            p.readout->setText(e.what());
        }
    });
    connect(p.magnification, &QDoubleSpinBox::valueChanged, this,
            [&p](double v) { p.drawing->set_factor(v); });
    connect(save, &QPushButton::clicked, this, [this, &p] {
        const auto path = QFileDialog::getSaveFileName(this, "Export load test",
                                                       "elastic-curve.csv", "CSV (*.csv)");
        if (!path.isEmpty()) {
            try {
                export_curve(path);
            } catch (const std::exception& e) {
                p.readout->setText(e.what());
            }
        }
    });
}
ElasticPanel::~ElasticPanel() = default;
void ElasticPanel::start_reference_test() {
    if (!impl_->run->isEnabled())
        throw std::logic_error("An elastic solve is already in progress.");
    impl_->fixture->setCurrentIndex(0);
    impl_->extension->setValue(.1);
    impl_->modulus->setValue(1);
    impl_->run->click();
}
const ElasticResult* ElasticPanel::result() const {
    return impl_->result ? &*impl_->result : nullptr;
}
void ElasticPanel::export_curve(const QString& path) const {
    if (!impl_->result || !impl_->result->solution)
        throw std::invalid_argument("Run a solved specimen before exporting.");
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        throw std::runtime_error(file.errorString().toStdString());
    QByteArray csv = "load_fraction,extension_m,left_reaction_N,right_reaction_N\n";
    for (const auto& v : impl_->result->solution->reaction_curve)
        csv += QByteArray::number(v.load_fraction, 'g', 17) + ',' +
               QByteArray::number(v.extension.si_value(), 'g', 17) + ',' +
               QByteArray::number(v.left_reaction.si_value(), 'g', 17) + ',' +
               QByteArray::number(v.right_reaction.si_value(), 'g', 17) + '\n';
    if (file.write(csv) != csv.size() || !file.commit())
        throw std::runtime_error(file.errorString().toStdString());
}
} // namespace wb::ui
