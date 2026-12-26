// The program of such a library; START is what it calls. MIT.
#include "Says.hpp"
#include <QtCore/QCoreApplication>
void START();

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	say("program");
	START();
	return 0;
}
