#include <QApplication>
#include <QSurfaceFormat>
#include <QVTKOpenGLNativeWidget.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkNew.h>
#include <vtkVersion.h>

#include <iostream>

int main(int argc, char** argv) {
    QSurfaceFormat::setDefaultFormat(QVTKOpenGLNativeWidget::defaultFormat());
    QApplication application(argc, argv);
    QVTKOpenGLNativeWidget view;
    vtkNew<vtkGenericOpenGLRenderWindow> window;
    view.setRenderWindow(window);
    const bool attached = view.renderWindow() == window.GetPointer();
    std::cout << "Qt=" << qVersion() << " VTK=" << vtkVersion::GetVTKVersion()
              << " window_attached=" << attached << '\n';
    return attached ? 0 : 1;
}
