#include "scene_view.hpp"

#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPointer>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVTKInteractor.h>
#include <QVTKOpenGLNativeWidget.h>

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkCellPicker.h>
#include <vtkCommand.h>
#include <vtkCutter.h>
#include <vtkDataSetMapper.h>
#include <vtkDoubleArray.h>
#include <vtkFloatArray.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkIdTypeArray.h>
#include <vtkImageData.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkLookupTable.h>
#include <vtkPlane.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>
#include <vtkThreshold.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace wb::ui {
namespace {
using namespace model;

const char* data_name(FieldKind kind) {
    switch (kind) {
    case FieldKind::occupancy:
        return "Occupancy";
    case FieldKind::tracer:
        return "Tracer fraction";
    case FieldKind::attenuation:
        return "Optical attenuation";
    case FieldKind::velocity:
        return "Speed";
    }
    throw std::invalid_argument("Unknown scene field");
}

class Canvas final : public QVTKOpenGLNativeWidget {
  public:
    using QVTKOpenGLNativeWidget::QVTKOpenGLNativeWidget;
    std::function<void(double, double)> pick;

  protected:
    void initializeGL() override {
        QVTKOpenGLNativeWidget::initializeGL();
        QTimer::singleShot(0, this, [this] {
            if (isValid())
                renderWindow()->Render();
        });
    }
    void showEvent(QShowEvent* event) override {
        QVTKOpenGLNativeWidget::showEvent(event);
        QTimer::singleShot(0, this, [this] {
            if (isValid())
                renderWindow()->Render();
        });
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && pick) {
            const auto* size = renderWindow()->GetSize();
            const auto point = event->position();
            const double x = point.x() * size[0] / std::max(width(), 1);
            const double y = size[1] - 1 - point.y() * size[1] / std::max(height(), 1);
            pick(x, y);
            event->accept();
        } else {
            QVTKOpenGLNativeWidget::mouseDoubleClickEvent(event);
        }
    }
};

void set_camera_values(vtkCamera* camera, const CameraState& value) {
    camera->SetPosition(value.position.data());
    camera->SetFocalPoint(value.focal_point.data());
    camera->SetViewUp(value.up.data());
    camera->SetParallelProjection(value.parallel_projection);
    camera->SetParallelScale(value.parallel_scale);
    camera->SetViewAngle(value.view_angle_degrees);
    camera->SetClippingRange(value.clipping_range.data());
}
CameraState camera_values(vtkCamera* camera) {
    CameraState value;
    camera->GetPosition(value.position.data());
    camera->GetFocalPoint(value.focal_point.data());
    camera->GetViewUp(value.up.data());
    value.parallel_projection = camera->GetParallelProjection() != 0;
    value.parallel_scale = camera->GetParallelScale();
    value.view_angle_degrees = camera->GetViewAngle();
    camera->GetClippingRange(value.clipping_range.data());
    return value;
}

vtkSmartPointer<vtkPolyData> grid_edges(const GridGeometry& grid) {
    vtkNew<vtkPoints> points;
    points->SetDataTypeToDouble();
    vtkNew<vtkCellArray> lines;
    for (int i = 0; i < 8; ++i) {
        Vec3 position{};
        for (int d = 0; d < 3; ++d) {
            if ((i & (1 << d)) != 0)
                position[d] = static_cast<double>(grid.shape[d]) * grid.spacing[d];
        }
        points->InsertNextPoint(grid.world(position).data());
        for (int d = 0; d < 3; ++d)
            if ((i & (1 << d)) == 0) {
                const vtkIdType pair[]{i, i | (1 << d)};
                lines->InsertNextCell(2, pair);
            }
    }
    auto poly = vtkSmartPointer<vtkPolyData>::New();
    poly->SetPoints(points);
    poly->SetLines(lines);
    return poly;
}

vtkSmartPointer<vtkImageData> structured_data(const Snapshot& snapshot,
                                              const PreviewHandle& preview) {
    const auto& grid = preview ? preview->grid : snapshot.grid;
    const auto count = static_cast<vtkIdType>(grid.cell_count());
    auto data = vtkSmartPointer<vtkImageData>::New();
    for (auto n : grid.shape)
        if (n >= static_cast<std::size_t>(std::numeric_limits<int>::max()))
            throw std::invalid_argument("Grid dimension exceeds the VTK display range");
    data->SetDimensions(static_cast<int>(grid.shape[0]) + 1, static_cast<int>(grid.shape[1]) + 1,
                        static_cast<int>(grid.shape[2]) + 1);
    data->SetOrigin(grid.origin.data());
    data->SetSpacing(grid.spacing.data());
    const auto& a = grid.axes;
    data->SetDirectionMatrix(a[0][0], a[1][0], a[2][0], a[0][1], a[1][1], a[2][1], a[0][2], a[1][2],
                             a[2][2]);
    const auto add = [&](FieldKind kind, const std::vector<double>& source) {
        vtkNew<vtkDoubleArray> values;
        values->SetName(data_name(kind));
        values->SetNumberOfValues(count);
        std::copy(source.begin(), source.end(), values->GetPointer(0));
        data->GetCellData()->AddArray(values);
    };
    if (preview) {
        const auto add_float = [&](FieldKind kind, const std::vector<float>& source) {
            vtkNew<vtkFloatArray> values;
            values->SetName(data_name(kind));
            values->SetNumberOfValues(count);
            std::copy(source.begin(), source.end(), values->GetPointer(0));
            data->GetCellData()->AddArray(values);
        };
        add_float(FieldKind::occupancy, preview->occupancy);
        if (preview->key.field != FieldKind::occupancy)
            add_float(preview->key.field, preview->values);
    } else {
        add(FieldKind::occupancy, snapshot.fields.occupancy);
        add(FieldKind::tracer, snapshot.fields.tracer);
        add(FieldKind::attenuation, snapshot.fields.attenuation);
        if (snapshot.fields.velocity) {
            vtkNew<vtkDoubleArray> speed;
            speed->SetName(data_name(FieldKind::velocity));
            speed->SetNumberOfValues(count);
            for (vtkIdType i = 0; i < count; ++i) {
                const auto& v = (*snapshot.fields.velocity)[static_cast<std::size_t>(i)];
                speed->SetValue(i, std::hypot(v[0], v[1], v[2]));
            }
            data->GetCellData()->AddArray(speed);
        }
    }
    vtkNew<vtkIdTypeArray> ids;
    ids->SetName("Source cell");
    ids->SetNumberOfValues(count);
    for (vtkIdType i = 0; i < count; ++i)
        ids->SetValue(i, i);
    data->GetCellData()->AddArray(ids);
    return data;
}

QPixmap colors(vtkLookupTable* table) {
    // Viridis samples in ascending lightness. The legend uses the same 256 entries as the mapper.
    const std::array<QColor, 9> stops{QColor("#440154"), QColor("#472d7b"), QColor("#3b528b"),
                                      QColor("#2c728e"), QColor("#21918c"), QColor("#28ae80"),
                                      QColor("#5ec962"), QColor("#addc30"), QColor("#fde725")};
    QImage strip(256, 8, QImage::Format_RGB32);
    table->SetNumberOfTableValues(256);
    table->Build();
    for (int i = 0; i < 256; ++i) {
        const double u = i * 8.0 / 255.0;
        const auto j = std::min(static_cast<std::size_t>(u), stops.size() - 2);
        const double blend = u - static_cast<double>(j);
        const auto& a = stops[j];
        const auto& b = stops[j + 1];
        const auto color =
            QColor::fromRgbF(static_cast<float>(std::lerp(a.redF(), b.redF(), blend)),
                             static_cast<float>(std::lerp(a.greenF(), b.greenF(), blend)),
                             static_cast<float>(std::lerp(a.blueF(), b.blueF(), blend)));
        table->SetTableValue(i, color.redF(), color.greenF(), color.blueF(), 1.0);
        for (int y = 0; y < strip.height(); ++y)
            strip.setPixelColor(i, y, color);
    }
    return QPixmap::fromImage(strip);
}
} // namespace

struct SceneView::Impl {
    SceneView* owner;
    Canvas* canvas;
    QLabel *time, *legend, *low, *high, *strip, *resolution;
    QToolButton* section_button;
    QDoubleSpinBox* section_depth;
    vtkNew<vtkRenderer> renderer;
    vtkNew<vtkGenericOpenGLRenderWindow> window;
    vtkNew<vtkLookupTable> table;
    vtkNew<vtkDataSetMapper> mapper;
    vtkNew<vtkActor> actor, outline;
    vtkNew<vtkPolyDataMapper> outline_mapper;
    vtkNew<vtkActor> sample_outline;
    vtkNew<vtkPolyDataMapper> sample_mapper;
    std::optional<StepKey> sample_source;
    vtkNew<vtkThreshold> occupied;
    vtkNew<vtkCutter> cutter;
    vtkNew<vtkPlane> plane;
    vtkNew<vtkCellPicker> picker;
    AcceptedSnapshot data;
    PreviewHandle preview;
    FieldKind field = FieldKind::tracer;
    std::array<double, 2> range{0, 1};
    SectionPlane section{};
    QPointer<SceneView> peer;
    PickHandler handler;
    bool changing{}, pending_draw{};
    unsigned long camera_observer{};

    Impl(SceneView* widget, const QString& title) : owner(widget), canvas(new Canvas(widget)) {
        owner->setObjectName("scientificScene");
        owner->setAttribute(Qt::WA_StyledBackground);
        owner->setStyleSheet("QWidget#scientificScene{background:#20252b;color:#ecf0f2;} "
                             "QLabel{color:#d4dee2;background:transparent;} "
                             "QLabel#sceneTitle{color:#f2f5f6;font-weight:600;}"
                             "QToolButton,QDoubleSpinBox{background:#303940;color:#ecf0f2;border:"
                             "1px solid #515e66;border-radius:3px;padding:2px 5px;}"
                             "QToolButton:checked{background:#27515a;color:white;}");
        auto* layout = new QVBoxLayout(owner);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        auto* top = new QHBoxLayout;
        top->setContentsMargins(14, 8, 14, 8);
        top->setSpacing(8);
        auto* name = new QLabel(title, owner);
        name->setObjectName("sceneTitle");
        top->addWidget(name);
        top->addStretch();
        section_button = new QToolButton(owner);
        section_button->setText("Section");
        section_button->setCheckable(true);
        section_button->setEnabled(false);
        section_button->setToolTip("Show a section through both specimens");
        top->addWidget(section_button);
        section_depth = new QDoubleSpinBox(owner);
        section_depth->setAccessibleName("Section depth");
        section_depth->setToolTip("Plane offset from the grid origin along its normal");
        section_depth->setDecimals(6);
        section_depth->setSuffix(" m");
        section_depth->setKeyboardTracking(false);
        section_depth->hide();
        top->addWidget(section_depth);
        QObject::connect(section_button, &QToolButton::toggled, owner, [this](bool enabled) {
            if (!data)
                return;
            auto selected = section;
            if (enabled && !section_initialized) {
                const auto& grid = data->grid;
                Vec3 midpoint{};
                for (int d = 0; d < 3; ++d)
                    midpoint[d] = 0.5 * grid.shape[d] * grid.spacing[d];
                selected.origin = grid.world(midpoint);
                selected.normal = grid.axes[2];
            }
            selected.enabled = enabled;
            owner->set_section(selected);
        });
        QObject::connect(section_depth, &QDoubleSpinBox::valueChanged, owner, [this](double depth) {
            if (!data || !section.enabled)
                return;
            auto selected = section;
            const auto normal = unit_normal();
            const auto current = dot(section.origin, normal) - dot(data->grid.origin, normal);
            for (int d = 0; d < 3; ++d)
                selected.origin[d] += (depth - current) * normal[d];
            owner->set_section(selected);
        });
        time = new QLabel(owner);
        top->addWidget(time);
        layout->addLayout(top);
        layout->addWidget(canvas, 1);
        auto* bar = new QHBoxLayout;
        bar->setContentsMargins(14, 8, 14, 8);
        bar->setSpacing(7);
        legend = new QLabel(owner);
        low = new QLabel(owner);
        high = new QLabel(owner);
        strip = new QLabel(owner);
        strip->setPixmap(colors(table));
        strip->setScaledContents(true);
        strip->setFixedHeight(6);
        strip->setMaximumWidth(120);
        strip->setMinimumWidth(28);
        bar->addWidget(legend);
        resolution = new QLabel(owner);
        resolution->setObjectName("displayResolution");
        resolution->setToolTip("Display grid and full scientific grid, in cells");
        resolution->hide();
        bar->addWidget(resolution);
        bar->addStretch(1);
        bar->addWidget(low);
        bar->addWidget(strip, 1);
        bar->addWidget(high);
        layout->addLayout(bar);
        canvas->setMinimumSize(90, 90);
        canvas->setAccessibleName(title + " scientific view");
        canvas->setToolTip(
            "Drag to rotate. Scroll to zoom. Double-click a cell to select its sample region.");
        canvas->setRenderWindow(window);
        window->SetMultiSamples(0);
        window->AddRenderer(renderer);
        renderer->SetBackground(0.079, 0.094, 0.112);
        vtkNew<vtkInteractorStyleTrackballCamera> style;
        canvas->interactor()->SetInteractorStyle(style);
        occupied->SetInputArrayToProcess(0, 0, 0, vtkDataObject::FIELD_ASSOCIATION_CELLS,
                                         "Occupancy");
        occupied->SetThresholdFunction(vtkThreshold::THRESHOLD_UPPER);
        occupied->SetUpperThreshold(std::numeric_limits<double>::denorm_min());
        occupied->SetOutputPointsPrecision(vtkAlgorithm::DOUBLE_PRECISION);
        cutter->SetCutFunction(plane);
        cutter->SetOutputPointsPrecision(vtkAlgorithm::DOUBLE_PRECISION);
        cutter->SetInputConnection(occupied->GetOutputPort());
        mapper->SetInputConnection(occupied->GetOutputPort());
        mapper->SetLookupTable(table);
        mapper->SetScalarModeToUseCellFieldData();
        mapper->SetColorModeToMapScalars();
        actor->SetMapper(mapper);
        actor->GetProperty()->LightingOff();
        outline->SetMapper(outline_mapper);
        outline->PickableOff();
        outline->GetProperty()->SetColor(0.48, 0.57, 0.62);
        outline->GetProperty()->SetOpacity(0.45);
        renderer->AddActor(actor);
        renderer->AddActor(outline);
        sample_outline->SetMapper(sample_mapper);
        sample_outline->PickableOff();
        sample_outline->GetProperty()->SetColor(1., 0.48, 0.13);
        sample_outline->GetProperty()->SetLineWidth(3.);
        sample_outline->VisibilityOff();
        renderer->AddActor(sample_outline);
        actor->VisibilityOff();
        outline->VisibilityOff();
        picker->PickFromListOn();
        picker->AddPickList(actor);
        canvas->pick = [this](double x, double y) { pick(x, y); };
        camera_observer = renderer->GetActiveCamera()->AddObserver(vtkCommand::ModifiedEvent, this,
                                                                   &Impl::camera_changed);
        select_field(field, range);
    }

    ~Impl() {
        renderer->GetActiveCamera()->RemoveObserver(camera_observer);
        canvas->pick = {};
        canvas->setRenderWindow(static_cast<vtkGenericOpenGLRenderWindow*>(nullptr));
    }
    void draw() {
        if (pending_draw || !canvas->isVisible())
            return;
        pending_draw = true;
        QTimer::singleShot(0, owner, [this] {
            pending_draw = false;
            if (canvas->isVisible() && canvas->isValid())
                window->Render();
        });
    }
    void camera_changed() {
        if (!changing && peer)
            peer->impl_->apply_camera(camera_values(renderer->GetActiveCamera()));
        draw();
    }
    void apply_camera(const CameraState& value) {
        changing = true;
        set_camera_values(renderer->GetActiveCamera(), value);
        changing = false;
        draw();
    }
    void select_field(FieldKind kind, std::array<double, 2> limits) {
        field = kind;
        range = limits;
        mapper->SelectColorArray(data_name(kind));
        mapper->SetScalarRange(limits.data());
        legend->setText(QString("%1 [%2]").arg(
            data_name(kind), QString::fromStdString(std::string(field_unit(kind)))));
        low->setText(QString::number(limits[0], 'g', 4));
        high->setText(QString::number(limits[1], 'g', 4));
        const bool available =
            !data || field != FieldKind::velocity || data->fields.velocity.has_value();
        if (!available)
            legend->setText("Speed [m/s] unavailable");
        const bool mapped =
            !preview || field == FieldKind::occupancy || field == preview->key.field;
        if (available && !mapped)
            legend->setText(legend->text() + " · awaiting preview");
        actor->SetVisibility(data && available && mapped);
        draw();
    }
    bool section_initialized{};
    Vec3 unit_normal() const {
        const auto& n = section.normal;
        const auto length = std::hypot(n[0], n[1], n[2]);
        return {n[0] / length, n[1] / length, n[2] / length};
    }
    void update_section_controls() {
        QSignalBlocker block_button(section_button), block_depth(section_depth);
        section_button->setEnabled(static_cast<bool>(data));
        section_button->setChecked(section.enabled);
        section_depth->setVisible(data && section.enabled);
        if (!data || !section.enabled)
            return;
        const auto& grid = data->grid;
        const auto normal = unit_normal();
        double low_offset = 0, high_offset = 0;
        for (int d = 0; d < 3; ++d) {
            const auto projection = dot(grid.axes[d], normal) * grid.shape[d] * grid.spacing[d];
            low_offset += std::min(0., projection);
            high_offset += std::max(0., projection);
        }
        const auto offset = dot(section.origin, normal) - dot(grid.origin, normal);
        section_depth->setRange(std::min(low_offset, offset), std::max(high_offset, offset));
        section_depth->setSingleStep((high_offset - low_offset) / 100.);
        section_depth->setValue(offset);
    }
    void cut(const SectionPlane& value) {
        section = value;
        section_initialized = value != SectionPlane{};
        update_section_controls();
        plane->SetOrigin(value.origin.data());
        plane->SetNormal(value.normal.data());
        mapper->SetInputConnection(value.enabled ? cutter->GetOutputPort()
                                                 : occupied->GetOutputPort());
        draw();
    }
    std::optional<SampleRegion> region(CellIndex cell, std::size_t radius) const {
        if (!data || data->fields.occupancy[data->grid.offset(cell)] <= 0)
            return {};
        const auto& grid = data->grid;
        SampleRegion bounds{grid.id, {}, {}};
        for (std::size_t d = 0; d < 3; ++d) {
            const auto lo = cell[d] - std::min(cell[d], radius);
            const auto hi = cell[d] + std::min(grid.shape[d] - 1 - cell[d], radius) + 1;
            bounds.lower[d] = static_cast<double>(lo) * grid.spacing[d];
            bounds.upper[d] = static_cast<double>(hi) * grid.spacing[d];
        }
        return bounds;
    }
    void pick(double x, double y) {
        if (!handler || !data || !picker->Pick(x, y, 0, renderer))
            return;
        auto* picked = picker->GetDataSet();
        if (!picked || picker->GetCellId() < 0)
            return;
        auto* ids = vtkIdTypeArray::SafeDownCast(picked->GetCellData()->GetArray("Source cell"));
        if (!ids || picker->GetCellId() >= ids->GetNumberOfValues())
            return;
        const auto i = static_cast<std::size_t>(ids->GetValue(picker->GetCellId()));
        const auto& display_grid = preview ? preview->grid : data->grid;
        const auto& s = display_grid.shape;
        if (i >= display_grid.cell_count())
            return;
        CellIndex cell{i % s[0], (i / s[0]) % s[1], (i / s[0]) / s[1]};
        if (s != data->grid.shape) {
            Vec3 world{};
            picker->GetPickPosition(world.data());
            auto local = data->grid.local(world);
            for (int d = 0; d < 3; ++d) {
                // An exterior face belongs to the picked preview cell. Resolve its interior
                // side in the finer frame so touching the top face still selects a source cell.
                const auto epsilon = 1e-7 * data->grid.spacing[d];
                local[d] = std::clamp(local[d], cell[d] * display_grid.spacing[d] + epsilon,
                                      (cell[d] + 1) * display_grid.spacing[d] - epsilon);
            }
            const auto source_cell = data->grid.locate(data->grid.world(local));
            if (!source_cell)
                return;
            cell = *source_cell;
        }
        if (auto bounds = region(cell, 0))
            handler(data->key, *bounds);
    }
};

SceneView::SceneView(QString title, QWidget* parent)
    : QWidget(parent), impl_(std::make_unique<Impl>(this, title)) {}
SceneView::~SceneView() = default;
AcceptedSnapshot SceneView::snapshot() const {
    return impl_->data;
}
void SceneView::apply_snapshot(AcceptedSnapshot snapshot, PreviewHandle preview) {
    if (!snapshot)
        throw std::invalid_argument("Scene needs an accepted snapshot");
    if (preview) {
        if (preview->key.step != snapshot->key || preview->key.resolution != preview->grid.shape ||
            preview->grid.id != snapshot->grid.id ||
            preview->grid.origin != snapshot->grid.origin ||
            preview->grid.axes != snapshot->grid.axes ||
            preview->occupancy.size() != preview->grid.cell_count() ||
            preview->values.size() != preview->occupancy.size())
            throw std::invalid_argument("Preview does not describe this scientific source");
        for (int d = 0; d < 3; ++d)
            if (preview->grid.shape[d] > snapshot->grid.shape[d] ||
                preview->grid.spacing[d] !=
                    snapshot->grid.spacing[d] *
                        (static_cast<double>(snapshot->grid.shape[d]) / preview->grid.shape[d]))
                throw std::invalid_argument(
                    "Preview has different spatial support from the source");
    }
    auto image = structured_data(*snapshot, preview);
    const bool initial = !impl_->data;
    const bool changed = initial || impl_->data->grid != snapshot->grid;
    if (changed)
        impl_->outline_mapper->SetInputData(grid_edges(snapshot->grid));
    impl_->occupied->SetInputData(image);
    impl_->data = std::move(snapshot);
    impl_->sample_outline->SetVisibility(impl_->sample_source == impl_->data->key);
    impl_->preview = std::move(preview);
    impl_->resolution->setVisible(static_cast<bool>(impl_->preview));
    const auto shape_name = [](const CellIndex& s) {
        return QString("%1×%2×%3").arg(s[0]).arg(s[1]).arg(s[2]);
    };
    if (impl_->preview) {
        const auto shape = impl_->preview->grid.shape;
        const auto source = impl_->data->grid.shape;
        impl_->resolution->setText(
            shape != source
                ? QString("Preview %1 · source %2").arg(shape_name(shape), shape_name(source))
                : QString("Preview %1").arg(shape_name(shape)));
    } else {
        impl_->resolution->setText("");
    }
    impl_->update_section_controls();
    impl_->outline->VisibilityOn();
    impl_->select_field(impl_->field, impl_->range);
    impl_->time->setText(QString("%1 s").arg(impl_->data->time.si_value(), 0, 'g', 7));
    if (initial) {
        auto* camera = impl_->renderer->GetActiveCamera();
        impl_->changing = true;
        camera->SetPosition(1.2, -1.7, 1.3);
        camera->SetFocalPoint(0, 0, 0);
        camera->SetViewUp(0, 0, 1);
        camera->ParallelProjectionOn();
        impl_->renderer->ResetCamera();
        impl_->changing = false;
        if (impl_->peer && impl_->peer->snapshot())
            impl_->apply_camera(impl_->peer->view_state().camera);
    }
    impl_->draw();
}
ViewState SceneView::view_state() const {
    if (!impl_->data)
        throw std::logic_error("Scene has no accepted step");
    return {impl_->data->key, impl_->data->grid.id,
            impl_->field,     camera_values(impl_->renderer->GetActiveCamera()),
            impl_->section,   impl_->range};
}
void SceneView::restore_view(const ViewState& value) {
    if (!impl_->data || value.step != impl_->data->key || value.frame != impl_->data->grid.id)
        throw std::invalid_argument("Scene bookmark references a different step or frame");
    impl_->select_field(value.field, value.color_range);
    impl_->cut(value.section);
    impl_->apply_camera(value.camera);
}
void SceneView::synchronize_with(SceneView& peer) {
    if (&peer == this)
        return;
    if (impl_->peer)
        impl_->peer->impl_->peer = nullptr;
    if (peer.impl_->peer)
        peer.impl_->peer->impl_->peer = nullptr;
    impl_->peer = &peer;
    peer.impl_->peer = this;
    peer.impl_->select_field(impl_->field, impl_->range);
    peer.impl_->cut(impl_->section);
    if (impl_->data)
        peer.impl_->apply_camera(camera_values(impl_->renderer->GetActiveCamera()));
}
void SceneView::set_camera(const CameraState& value) {
    impl_->apply_camera(value);
    if (impl_->peer)
        impl_->peer->impl_->apply_camera(value);
}
void SceneView::set_section(const SectionPlane& value) {
    if (!std::ranges::all_of(value.origin, [](double x) { return std::isfinite(x); }) ||
        !std::ranges::all_of(value.normal, [](double x) { return std::isfinite(x); }) ||
        !(dot(value.normal, value.normal) > 0))
        throw std::invalid_argument("Invalid section plane");
    impl_->cut(value);
    if (impl_->peer)
        impl_->peer->impl_->cut(value);
}
void SceneView::set_field(FieldKind field, std::array<double, 2> range) {
    if (!std::isfinite(range[0]) || !std::isfinite(range[1]) || range[0] >= range[1])
        throw std::invalid_argument("Scene color limits must be finite and increasing");
    impl_->select_field(field, range);
    if (impl_->peer)
        impl_->peer->impl_->select_field(field, range);
}
std::optional<SampleRegion> SceneView::region_at(Vec3 world, std::size_t radius) const {
    if (!impl_->data)
        return {};
    const auto cell = impl_->data->grid.locate(world);
    return cell ? impl_->region(*cell, radius) : std::nullopt;
}
void SceneView::on_pick(PickHandler handler) {
    impl_->handler = std::move(handler);
}
void SceneView::mark_region(const StepKey& key, const SampleRegion& region) {
    const auto d = snapshot();
    if (!d || d->key != key || d->grid.id != region.frame) {
        clear_region();
        return;
    }
    region.validate();
    Vec3 extent{};
    for (size_t a = 0; a < 3; ++a)
        extent[a] = region.upper[a] - region.lower[a];
    GridGeometry box{region.frame, {1, 1, 1}, extent, d->grid.world(region.lower), d->grid.axes};
    impl_->sample_mapper->SetInputData(grid_edges(box));
    impl_->sample_source = key;
    impl_->sample_outline->VisibilityOn();
    impl_->draw();
}
void SceneView::clear_region() {
    impl_->sample_source.reset();
    impl_->sample_outline->VisibilityOff();
    impl_->draw();
}
QString SceneView::displayed_unit() const {
    return QString::fromStdString(std::string(field_unit(impl_->field)));
}
} // namespace wb::ui
