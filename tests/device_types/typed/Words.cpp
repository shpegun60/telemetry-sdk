// A program that leaves Qt's words as they are, and a device with a group called
// `signals`: both work side by side. MIT.
#include <QtCore/QObject>
#include <thermostat/Device.hpp>
#include <QtCore/QCoreApplication>
#include <cstdio>

class Window : public QObject {
	Q_OBJECT
public:
	explicit Window(telemetry::integration::qt::ConnectionSession& session) : device_(session)
	{}

public slots:

	void ask()
	{
		device_.signals_.Wave.read(this, [this](const auto& now) {
			emit said(now ? QString::number(now.value()) : now.problem());
		});
		device_.read<"signals/Wave">(this, [this](const auto& now) {
			emit said(now ? QString::number(now.value()) : now.problem());
		});
	}

signals:
	void said(const QString& words);

private:
	thermostat::Device device_;
};

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	telemetry::integration::qt::ConnectionSession session;
	Window window{session};
	int said = 0;
	QObject::connect(&window, &Window::said, &app, [&](const QString& words) {
		std::printf("%s\n", qUtf8Printable(words));
		if (++said == 2)
			QCoreApplication::exit(0);
	});
	window.ask();
	return QCoreApplication::exec();
}

#include "Words.moc"
