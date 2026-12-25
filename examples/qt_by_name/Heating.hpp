/*
 * @file Heating.hpp
 * @brief A class of a Qt program that reads, writes and calls by name.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * What stands between the `heating:begin` and `heating:end` markers is the
 * block of doc/user/QtByName.md; tests/device_files/run.py fails when the two
 * differ.
 */
#ifndef TELEMETRY_EXAMPLES_QT_BY_NAME_HEATING_HPP
#define TELEMETRY_EXAMPLES_QT_BY_NAME_HEATING_HPP
#pragma once

#include <integration/qt/ConnectionSession.hpp>

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVariantMap>

#include <functional>
#include <utility>

using telemetry::integration::qt::ConnectionSession;

// heating:begin
class Heating : public QObject {
public:
	Heating(ConnectionSession& session, std::function<void(QString)> say)
	    : session_(session), say_(std::move(say))
	{}

	// Reads the limit, adds half a degree and writes it back.
	void warmer()
	{
		const auto limit = session_.endpoint("room/Limit");
		limit.read<float>(this, [this, limit](const auto& now) {
			if (!now)
				return say_(now.problem());
			limit.write(this, now.value() + 0.5F, [this](const auto& answer) {
				say_(answer ? "done" : answer.problem());
			});
		});
	}

	// Asks the device to add two numbers: a Service, called with a struct.
	void add(int a, int b)
	{
		const QVariantMap pair{{"a", a}, {"b", b}};
		session_.endpoint("system/Add").call<QVariantMap>(this, pair, [this](const auto& sum) {
			say_(sum ? sum.value()["value"].toString() : sum.problem());
		});
	}

	// Restarts it: a Command that takes nothing.
	void restart()
	{
		session_.endpoint("system/Restart").call(this, [this](const auto& answer) {
			if (answer.unknown())
				return say_("look at the device: " + answer.problem());
			say_(answer ? "restarting" : answer.problem());
		});
	}

private:
	ConnectionSession& session_;
	std::function<void(QString)> say_;
};

// heating:end
#endif
