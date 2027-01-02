/*
 * @file LineFramer.cpp
 * @brief Lists of the files that must not start a new connection.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 */
#include "LineFramer.hpp"
#include <resource/protocol/Packets.hpp>
#include <wire/EncodedWire.hpp>
#include <wire/SubscribeWire.hpp>
#include <algorithm>
#include <array>
#include <utility>

namespace telemetry::integration::serial {
namespace {
namespace encoded = telemetry::protocol::encoded;
namespace files = resource::protocol::client;
namespace list = resource::protocol::wire;

bool listsFromStart(link::Input packet)
{
	std::array<std::byte, list::listRequestSize> start{};
	return files::makeList(start, 0).written == packet.size() && std::ranges::equal(packet, start);
}
} // namespace

std::size_t LineFramer::maxFrameBytes() const noexcept
{
	return framer_.maxFrameBytes();
}

std::size_t LineFramer::maxEncodedBytes(std::size_t packetBytes) const noexcept
{
	return framer_.maxEncodedBytes(packetBytes);
}

std::size_t LineFramer::encode(link::Input packet, link::Output out) noexcept
{
	// A probe goes out while a list is awaited, and is not the next request.
	if (encoded::parse(packet))
		return framer_.encode(packet, out);
	list_ = List::None;
	if (!listsFromStart(packet))
		return framer_.encode(packet, out);
	if (first_.empty()) {
		list_ = List::First;
		return framer_.encode(packet, out);
	}
	std::array<std::byte, list::listRequestSize> rest{};
	(void)files::makeList(rest, 1);
	list_ = List::Again;
	return framer_.encode(rest, out);
}

link::Feed LineFramer::feed(link::Input bytes) noexcept
{
	const auto fed = framer_.feed(bytes);
	if (fed.status != link::Status::Ready)
		return fed;
	// Values pushed, or a late reply to the connection before, are no list.
	const auto frame = framer_.frame();
	if (!encoded::subscribe::isPush(frame) && !encoded::parse(frame))
		readList();
	return fed;
}

void LineFramer::readList()
{
	const auto asked = std::exchange(list_, List::None);
	if (asked == List::None)
		return;
	const auto frame = framer_.frame();
	const auto page = files::parseList(frame);
	if (!page || page.response.status != resource::Status::Ok)
		return;
	const auto entries = frame.subspan(frame.size() == 1 ? 1 : list::chunkReplyHeaderSize);
	if (asked == List::First) {
		if (!page.response.paths.empty()) {
			const auto size = sizeof(std::uint16_t) + (*page.response.paths.begin()).size();
			first_.assign(entries.begin(), entries.begin() + std::ptrdiff_t(size));
		}
		return;
	}
	// With the first file back the page may be longer than a frame: what is too
	// much at its end is left for the next page.
	std::uint64_t next = page.response.next;
	bool eof = page.response.eof;
	std::size_t kept = 0, left = page.response.paths.size();
	const auto room = maxFrameBytes() - list::chunkReplyHeaderSize - first_.size();
	for (const auto path : page.response.paths) {
		const auto size = sizeof(std::uint16_t) + path.size();
		if (kept + size > room)
			break;
		kept += size;
		--left;
	}
	if (left != 0) {
		next -= left;
		eof = false;
	}
	whole_.assign(frame.begin(), frame.begin() + std::ptrdiff_t(list::chunkReplyHeaderSize));
	whole_.insert(whole_.end(), first_.begin(), first_.end());
	whole_.insert(whole_.end(), entries.begin(), entries.begin() + std::ptrdiff_t(kept));
	// The reply's header: a status, where the next page begins, whether this is
	// the last one, and how many bytes the entries take.
	for (unsigned i = 0; i != 8; ++i)
		whole_[1 + i] = std::byte((next >> (8 * i)) & 0xff);
	whole_[9] = std::byte(eof);
	const auto count = whole_.size() - list::chunkReplyHeaderSize;
	whole_[10] = std::byte(count & 0xff);
	whole_[11] = std::byte(count >> 8);
}

link::Input LineFramer::frame() const noexcept
{
	return whole_.empty() ? framer_.frame() : link::Input{whole_};
}

void LineFramer::release() noexcept
{
	whole_.clear();
	framer_.release();
}

bool LineFramer::expect(link::Expect reply, resource::protocol::Op operation) noexcept
{
	return framer_.expect(reply, operation);
}

void LineFramer::close() noexcept
{
	whole_.clear();
	framer_.close();
}

void LineFramer::reset() noexcept
{
	framer_.reset();
	list_ = List::None;
	first_.clear();
	whole_.clear();
}
} // namespace telemetry::integration::serial
