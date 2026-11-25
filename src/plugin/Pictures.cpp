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
		if (t.empty()) {
			t = "Untitled";
		}
		if (t.size() > 48) {
			t.resize(48);
		}
		return t;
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
