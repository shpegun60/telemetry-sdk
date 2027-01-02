/*
 * @file Watch.hpp
 * @brief Device-pushed values by path: a watch's Fields resolved once, each push decoded.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * doc/DevicePushedValues.md. A device pushes the Fields of a subscription as
 * ReadMany items: ids, statuses and bytes. BasicWatchPaths<N> is the step
 * from the paths a program knows to that wire and back: resolve() turns
 * paths into the ids a Subscriber subscribes to, refusing in words a path
 * that is misspelt, names a Command, or names a value the device cannot push;
 * values() reads one push's items as decoded values, each with the position
 * of its path. No allocation and no transport: the Qt ConnectionSession and
 * a C++ host's own loop both drive it. A push's Fields are ReadMany items,
 * so it is part of dynamic_client.
 *
 * For a device that offers lists (wire/ListWire.hpp, since SDK 1.8.0) a path may
 * also name a member of a struct or an element of an array: resolve(schema,
 * paths, WatchOf::PartsToo), and items() in the place of ids(). May still change.
 */
#ifndef TELEMETRY_INTEGRATION_READ_MANY_WATCH_HPP
#define TELEMETRY_INTEGRATION_READ_MANY_WATCH_HPP
#pragma once

#include <integration/dynamic/DynamicClient.hpp>
#include <wire/ListWire.hpp>
#include <wire/SubscribeWire.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace telemetry::integration::read_many {
using dynamic::PathStatus;
using dynamic::ValueStatus;

// Whether a device can push this Field: a scalar or an enum of 1, 2, 4 or 8
// bytes, as its SubscriptionEndpoint admits.
[[nodiscard]] inline bool pushable(const runtime::RuntimeType& type) noexcept
{
	return (type.kind == TypeKind::Scalar || type.kind == TypeKind::Enum) &&
	       (type.wireBytes == 1 || type.wireBytes == 2 || type.wireBytes == 4 ||
	        type.wireBytes == 8);
}

// One value of a push, as ReadMany's items are: the device's status for the
// Field, and its value when it could read it. index is the position of the
// Field's path in the watch. The view borrows the push until the call ends.
struct WatchedValue {
	std::size_t index = 0;
	std::uint32_t id = 0;
	protocol::encoded::read_many::ItemStatus status =
	    protocol::encoded::read_many::ItemStatus::ReadError;
	ValueStatus valueStatus = ValueStatus::NoValue;
	runtime::DynamicValueView value{};

	[[nodiscard]] bool hasValue() const noexcept
	{
		return valueStatus == ValueStatus::Ok && value.valid();
	}
};

// The values of one push, decoded as they are read:
//   for (const auto& item : values) use(paths[item.index], item.value.get<float>());
// Every holds every Field of the watch each period, Changed only those that
// changed, and a heartbeat none; a device that offers lists sends all of them
// at a heartbeat, and no push is empty. A Field whose bytes do not fit its type
// has valueStatus InvalidPayload and leaves the others alone.
class WatchValues {
	using Items = protocol::encoded::subscribe::ItemsResult;

public:
	class Iterator {
	public:
		using value_type = WatchedValue;
		using difference_type = std::ptrdiff_t;

		Iterator() noexcept = default;

		[[nodiscard]] WatchedValue operator*() const noexcept
		{
			if (owner_->listed_)
				return owner_->valueOf(*inList_, next_);
			const auto item = *at_;
			WatchedValue value{owner_->find(item.id, next_), item.id, item.status};
			if (item.status != protocol::encoded::read_many::ItemStatus::Ok)
				return value;
			value.valueStatus = ValueStatus::InvalidPayload;
			if (value.index == owner_->ids_.size())
				return value;
			const auto type = owner_->types_[value.index];
			const auto* found = owner_->schema_->type(type);
			if (!found || item.payload.size() != found->wireBytes)
				return value;
			const auto view = owner_->schema_->view(type, item.payload);
			if (!view)
				return value;
			value.valueStatus = ValueStatus::Ok;
			value.value = view.value;
			return value;
		}

		Iterator& operator++() noexcept
		{
			if (owner_->listed_) {
				++next_;
				seek();
				return *this;
			}
			// The items come in the watch's order, so the next path is after this one.
			const auto index = owner_->find((*at_).id, next_);
			next_ = index < owner_->ids_.size() ? index + 1 : index;
			++at_;
			return *this;
		}

		[[nodiscard]] friend bool operator==(const Iterator& left, const Iterator& right) noexcept
		{
			return left.at_ == right.at_ &&
			       (left.owner_ == nullptr || !left.owner_->listed_ || left.next_ == right.next_);
		}

	private:
		Iterator(const WatchValues* owner, Items::Iterator at) noexcept : owner_(owner), at_(at)
		{}

		Iterator(const WatchValues* owner, std::size_t path) noexcept : owner_(owner), next_(path)
		{
			seek();
		}

		// Of a list: to the item of this path, or of the next one that came. The list has the parts of
		// one Field together where the paths may not, and only then this begins it again.
		void seek() noexcept
		{
			const protocol::encoded::lists::PushItems items(owner_->push_, owner_->held_);
			for (const auto& places = owner_->places_; next_ < places.size(); ++next_) {
				const auto place = places[next_];
				if (next_ == 0 || place < places[next_ - 1])
					inList_ = items.begin();
				while (inList_ != items.end() && (*inList_).index < place)
					++inList_;
				if (inList_ != items.end() && (*inList_).index == place)
					return;
			}
		}

		const WatchValues* owner_ = nullptr;
		Items::Iterator at_{};
		protocol::encoded::lists::PushItems::Iterator inList_{};
		std::size_t next_ = 0;
		friend class WatchValues;
	};

	WatchValues() noexcept = default;

	// The values this push holds; 0 for a heartbeat.
	[[nodiscard]] std::size_t size() const noexcept
	{
		return listed_ ? push_.there : items_ ? items_.count : 0;
	}

	[[nodiscard]] bool empty() const noexcept
	{
		return size() == 0;
	}

	[[nodiscard]] Iterator begin() const noexcept
	{
		if (listed_)
			return {this, std::size_t{0}};
		return {this, items_.begin()};
	}

	[[nodiscard]] Iterator end() const noexcept
	{
		if (listed_)
			return {this, places_.size()};
		return {this, items_.end()};
	}

	// Pushes lost or skipped since the last one taken.
	std::uint32_t missed = 0;
	// Changed: nothing changed, the device is alive.
	bool heartbeat = false;
	// The device's own clock as it read these values, its milliseconds; only of a device that
	// offers lists, and 0 of another. Two pushes of one device are so far apart, whatever the
	// way to this computer took. May still change.
	std::uint32_t deviceMs = 0;

private:
	WatchValues(const runtime::RuntimeSchema& schema, std::span<const std::uint32_t> ids,
	            std::span<const TypeId> types, const Items& items) noexcept
	    : schema_(&schema), ids_(ids), types_(types), items_(items)
	{}

	WatchValues(const runtime::RuntimeSchema& schema, std::span<const TypeId> types,
	            std::span<const std::uint16_t> places, const protocol::encoded::lists::Push& push,
	            const protocol::encoded::lists::Held& held) noexcept
	    : deviceMs(push.deviceMs), schema_(&schema), types_(types), listed_(true), places_(places),
	      push_(push), held_(held)
	{}

	// The item of a list that this path is.
	[[nodiscard]] WatchedValue valueOf(const protocol::encoded::lists::PushItem& item,
	                                   std::size_t path) const noexcept
	{
		using Status = protocol::encoded::read_many::ItemStatus;
		using State = protocol::encoded::lists::State;
		WatchedValue value{path, held_.items[item.index].field,
		                   item.state == State::Ok            ? Status::Ok
		                   : item.state == State::Unavailable ? Status::Unavailable
		                                                      : Status::ReadError};
		if (item.state != State::Ok)
			return value;
		value.valueStatus = ValueStatus::InvalidPayload;
		const auto view = schema_->view(types_[path], item.bytes);
		if (!view)
			return value;
		value.valueStatus = ValueStatus::Ok;
		value.value = view.value;
		return value;
	}

	// The position of id at or after from; ids_.size() when it is not there.
	[[nodiscard]] std::size_t find(std::uint32_t id, std::size_t from) const noexcept
	{
		while (from < ids_.size() && ids_[from] != id)
			++from;
		return from;
	}

	const runtime::RuntimeSchema* schema_ = nullptr;
	std::span<const std::uint32_t> ids_{};
	std::span<const TypeId> types_{};
	Items items_{};
	bool listed_ = false;
	std::span<const std::uint16_t> places_{}; // of each path, its place in the list
	protocol::encoded::lists::Push push_{};
	protocol::encoded::lists::Held held_{};
	template<std::size_t>
	friend class BasicWatchPaths;
};

// What BasicWatchPaths::resolve() found: Ok, or the refusal and the path it is about.
struct WatchPathsResult {
	PathStatus status = PathStatus::NotAdmitted;
	// The path refused, by its position; the list's size when the list itself is.
	std::size_t index = 0;

	[[nodiscard]] explicit operator bool() const noexcept
	{
		return status == PathStatus::Ok;
	}
};

// What the paths of a watch may name. PartsToo is for a device that offers lists.
enum class WatchOf : std::uint8_t {
	WholeFields,
	PartsToo
};

// The Fields of one watch, from their paths, against one admission.
// Public methods:
// - resolve(): The paths to the ids a subscription names, or why one cannot be watched.
// - ids(): The ids, in the paths' order.
// - items(): The same as the items of a list, a part with its place in the Field. Those of one
//   Field stand together, for the device then reads it once for all of them.
// - pathOf(): Which path an item of items() is of.
// - values(): One push's items as decoded values.
template<std::size_t Capacity>
class BasicWatchPaths {
	static_assert(Capacity >= 1 && Capacity <= protocol::encoded::subscribe::wireMaxItems,
	              "a watch holds 1 to 16377 Fields");
	using Item = protocol::encoded::lists::Item;

public:
	using Result = WatchPathsResult;

	// Each path a whole Field the device can push (a number, a bool or an
	// enum), none twice. A refusal names the path by its position: NoEndpoint
	// or NoMember for one that does not resolve, WrongKind for a Command or a
	// Service, NotPushable for a struct, an array or a part of a Field, and
	// Repeated for a Field already named; with index paths.size(), an empty
	// list (NoEndpoint) or more than Capacity paths (TooMany).
	//   paths.resolve(schema, std::array<std::string_view, 2>{"adc/Ua", "adc/Ub"})
	// WatchOf::PartsToo: a number, a bool or an enum within a struct or an array is watched
	// too, "scope/Frame.Samples[3]", and only the same value twice is Repeated.
	[[nodiscard]] Result resolve(const runtime::RuntimeSchema& schema,
	                             std::span<const std::string_view> paths,
	                             WatchOf of = WatchOf::WholeFields) noexcept
	{
		count_ = 0;
		if (!schema.valid())
			return {PathStatus::NotAdmitted, paths.size()};
		if (paths.empty())
			return {PathStatus::NoEndpoint, 0};
		if (paths.size() > Capacity)
			return {PathStatus::TooMany, paths.size()};
		for (std::size_t i = 0; i < paths.size(); ++i) {
			const auto target = schema.resolvePath(paths[i]);
			if (!target)
				return {target.status == runtime::Status::MemberNotFound ||
				                target.status == runtime::Status::IndexOutOfRange
				            ? PathStatus::NoMember
				            : PathStatus::NoEndpoint,
				        i};
			const auto& endpoint = *target.value.endpoint;
			if (endpoint.category != descriptor::Category::Field)
				return {PathStatus::WrongKind, i};
			const auto leaf = target.value.handle.leafType();
			const auto first = target.value.handle.wireOffset();
			const auto* type = schema.type(leaf);
			if ((of == WatchOf::WholeFields && leaf != endpoint.typeId) || !type ||
			    !pushable(*type))
				return {PathStatus::NotPushable, i};
			// Behind the last part of its Field that is there already, or at the end.
			auto place = i;
			for (std::size_t k = 0; k < i; ++k)
				if (items_[k].field == endpoint.id) {
					if (items_[k].first == first)
						return {PathStatus::Repeated, i};
					place = k + 1;
				}
			std::copy_backward(items_.begin() + place, items_.begin() + i, items_.begin() + i + 1);
			std::copy_backward(paths_.begin() + place, paths_.begin() + i, paths_.begin() + i + 1);
			items_[place] = {endpoint.id, first, type->wireBytes};
			paths_[place] = static_cast<std::uint16_t>(i);
			ids_[i] = endpoint.id;
			types_[i] = leaf;
		}
		for (std::size_t place = 0; place < paths.size(); ++place)
			places_[paths_[place]] = static_cast<std::uint16_t>(place);
		count_ = paths.size();
		return {PathStatus::Ok, 0};
	}

	[[nodiscard]] std::span<const std::uint32_t> ids() const noexcept
	{
		return {ids_.data(), count_};
	}

	[[nodiscard]] std::span<const Item> items() const noexcept
	{
		return {items_.data(), count_};
	}

	[[nodiscard]] std::size_t pathOf(std::size_t item) const noexcept
	{
		return paths_[item];
	}

	// One push of a list, checked by the BasicListSubscriber that holds items(), as decoded
	// values; the schema is the one resolve() read. They borrow the push, the schema and these
	// paths, and nothing of the subscriber.
	[[nodiscard]] WatchValues values(const runtime::RuntimeSchema& schema,
	                                 const protocol::encoded::lists::Push& push,
	                                 const protocol::encoded::lists::Held& held,
	                                 std::uint32_t missed = 0) const noexcept
	{
		WatchValues values{schema, {types_.data(), count_}, {places_.data(), count_}, push, held};
		values.held_.items = items();
		values.missed = missed;
		return values;
	}

	// One push's items, checked by the Subscriber that holds ids(), as decoded
	// values; schema is the one resolve() read. They borrow the push and the schema.
	[[nodiscard]] WatchValues values(const runtime::RuntimeSchema& schema,
	                                 const protocol::encoded::subscribe::ItemsResult& items,
	                                 std::uint32_t missed = 0,
	                                 bool heartbeat = false) const noexcept
	{
		WatchValues values{schema, ids(), {types_.data(), count_}, items};
		values.missed = missed;
		values.heartbeat = heartbeat;
		return values;
	}

private:
	std::array<std::uint32_t, Capacity> ids_{};
	std::array<TypeId, Capacity> types_{};
	std::array<Item, Capacity> items_{};
	std::array<std::uint16_t, Capacity> paths_{}, places_{}; // of an item its path, and back
	std::size_t count_ = 0;
};

// A watch of ReadMany's 32 Fields, the default a device takes.
using WatchPaths = BasicWatchPaths<protocol::encoded::subscribe::defaultMaxItems>;

} // namespace telemetry::integration::read_many

#endif // TELEMETRY_INTEGRATION_READ_MANY_WATCH_HPP
