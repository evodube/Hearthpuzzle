// Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Pictures.h"

#include "Art.h"
#include "Dds.h"
#include "Frames.h"

namespace fs = std::filesystem;

namespace Pictures
{
	fs::path Folder()
	{
		std::error_code ec;
		return fs::absolute(fs::path(L"Data\\SKSE\\Plugins\\Hearthpuzzle\\Images"), ec);
	}

	fs::path ScreenshotFolder() { return Folder() / L"Screenshots"; }

	fs::path PathOf(const std::string& a_file) { return Folder() / Art::FromUtf8(a_file); }

	std::string TitleOf(const fs::path& a_file)
	{
		std::string t = Art::ToUtf8(a_file.stem());
		// a screenshot's time in brackets at the end comes off: "Whiterun (2026-11-25 10.15.03)" -> "Whiterun"
		if (const auto open = t.rfind(" ("); open != std::string::npos && !t.empty() && t.back() == ')') {
			const std::string inside = t.substr(open + 2, t.size() - open - 3);
			if (!inside.empty() && std::isdigit(static_cast<unsigned char>(inside[0]))) {
				t.resize(open);
			}
		}
		for (auto& c : t) {
			if (c == '_') {
				c = ' ';
			}
		}
		while (!t.empty() && t.back() == ' ') {
			t.pop_back();
		}
		return CleanTitle(std::move(t));
	}

	std::string CleanTitle(std::string a_t)
	{
		// a hash or a camera's number isn't a name: mostly hex digits / digits and no real word in it
		int letters = 0, hex = 0, digits = 0, other = 0;
		for (const unsigned char c : a_t) {
			if (std::isdigit(c)) {
				++digits;
			} else if (std::isxdigit(c)) {
				++hex;
			} else if (std::isalpha(c)) {
				++letters;
			} else {
				++other;
			}
		}
		const bool hash = a_t.size() >= 12 && letters == 0 && digits > 0 && other <= 2;
		const bool camera = digits >= 8 && letters <= 4 && letters + hex <= 6;  // IMG_20261125_101503, DSC01234 5678
		if (hash || camera || a_t.empty()) {
			return "Untitled";
		}
		if (a_t.size() > 48) {
			a_t.resize(48);
		}
		return a_t;
	}

	std::vector<Entry> List()
	{
		std::vector<Entry> out;
		std::error_code    ec;
		const auto         root = Folder();
		if (!fs::exists(root, ec)) {
			fs::create_directories(ScreenshotFolder(), ec);
			return out;
		}
		for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
			 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
			if (it.depth() > 1 || !it->is_regular_file(ec)) {
				continue;
			}
			auto ext = it->path().extension().wstring();
			std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
			if (ext != L".png" && ext != L".jpg" && ext != L".jpeg") {
				continue;
			}
			const auto rel = fs::relative(it->path(), root, ec);
			if (ec) {
				ec.clear();
				continue;
			}
			out.push_back({ Art::ToUtf8(rel), TitleOf(it->path()) });
		}
		std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.file < b.file; });
		return out;
	}

	namespace
	{
		struct Known
		{
			std::uintmax_t size = 0;
			std::int64_t   time = 0;
			std::string    print;
		};
		std::mutex                         g_printMtx;
		std::map<std::wstring, Known>      g_prints;  // full path (lower case) -> its fingerprint

		std::uint64_t Fnv(std::uint64_t a_h, const char* a_p, std::size_t a_n)
		{
			for (std::size_t i = 0; i < a_n; ++i) {
				a_h ^= static_cast<unsigned char>(a_p[i]);
				a_h *= 0x100000001B3ull;
			}
			return a_h;
		}
	}

	std::string Print(const std::string& a_file)
	{
		std::error_code ec;
		const auto      path = PathOf(a_file);
		const auto      size = fs::file_size(path, ec);
		if (ec || size == 0) {
			return {};
		}
		const auto time = fs::last_write_time(path, ec).time_since_epoch().count();
		auto       key = path.wstring();
		std::transform(key.begin(), key.end(), key.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
		{
			std::lock_guard lk(g_printMtx);
			if (const auto it = g_prints.find(key); it != g_prints.end() && it->second.size == size && it->second.time == time) {
				return it->second.print;
			}
		}
		std::ifstream f(path, std::ios::binary);
		if (!f) {
			return {};
		}
		constexpr std::size_t kPart = 64 * 1024;
		std::vector<char>     buf(kPart);
		std::uint64_t         h = 0xCBF29CE484222325ull;
		h = Fnv(h, reinterpret_cast<const char*>(&size), sizeof size);
		f.read(buf.data(), static_cast<std::streamsize>((std::min<std::uintmax_t>)(kPart, size)));
		h = Fnv(h, buf.data(), static_cast<std::size_t>(f.gcount()));
		if (size > kPart) {
			f.clear();
			f.seekg(-static_cast<std::streamoff>((std::min<std::uintmax_t>)(kPart, size - kPart)), std::ios::end);
			f.read(buf.data(), static_cast<std::streamsize>((std::min<std::uintmax_t>)(kPart, size - kPart)));
			h = Fnv(h, buf.data(), static_cast<std::size_t>(f.gcount()));
		}
		const auto print = fmt::format("#{:016x}", h);
		std::lock_guard lk(g_printMtx);
		g_prints[key] = { size, time, print };
		return print;
	}

	std::string Find(const std::string& a_print)
	{
		if (a_print.empty()) {
			return {};
		}
		for (const auto& e : List()) {
			if (Print(e.file) == a_print) {
				return e.file;
			}
		}
		return {};
	}

	int AutoShape(int a_w, int a_h)
	{
		if (a_w <= 0 || a_h <= 0) {
			return 0;
		}
		const double a = static_cast<double>(a_w) / a_h;
		int          best = 0;
		double       bestErr = 1e9;
		for (int i = 0; i < Frames::kShapeCount; ++i) {
			const double err = std::fabs(std::log(a / Frames::Aspect(i)));
			if (err < bestErr) {
				bestErr = err;
				best = i;
			}
		}
		return best;
	}

	std::pair<int, int> SizeFor(int a_shape, int a_long)
	{
		const auto& s = Frames::kShapes[Frames::ClampShape(a_shape)];
		const float scale = static_cast<float>(a_long) / (std::max)(s.canvasW, s.canvasH);
		auto        snap = [](float v) { return (std::max)(4, static_cast<int>(std::lround(v / 4.0f)) * 4); };
		return { snap(s.canvasW * scale), snap(s.canvasH * scale) };
	}

	bool Load(const std::string& a_file, int a_long, int a_shape, Loaded& a_out, std::string& a_error)
	{
		int   w = 0, h = 0;
		bool  notFound = false;
		auto* px = Dds::DecodePicture(PathOf(a_file), w, h, a_error, notFound);
		if (!px) {
			return false;
		}
		a_out.shape = a_shape >= 0 ? Frames::ClampShape(a_shape) : AutoShape(w, h);
		const auto [tw, th] = SizeFor(a_out.shape, (std::max)(256, a_long));
		a_out.w = tw;
		a_out.h = th;
		const bool ok = Dds::FitPixels(px, w, h, a_out.w, a_out.h, a_out.rgba);
		Dds::FreePixels(px);
		if (!ok) {
			a_error = "the picture couldn't be scaled";
			return false;
		}
		for (std::size_t i = 3; i < a_out.rgba.size(); i += 4) {
			a_out.rgba[i] = 255;
		}
		return true;
	}
}
