#pragma once

#include "Engine/Core/Log/Log.h"
#include <filesystem>
#include <string>
#include <system_error>

// Non-throwing filesystem helpers for the content browser.
namespace df::editor
{
	namespace fsops
	{
		// Directory listing that never throws: the editor has no handler above the frame, so a filesystem_error
		// (permissions, a folder deleted under us, an invalid name) would reach std::terminate.
		template<typename Fn>
		void forEachDirectoryEntry(const std::filesystem::path& dir, Fn&& fn)
		{
			std::error_code ec;
			std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec);
			for (const std::filesystem::directory_iterator end; !ec && it != end; it.increment(ec))
			{
				if (!fn(*it))
				{
					break;
				}
			}
			if (ec)
			{
				DF_LOG_WARN("ContentBrowser", "Cannot list {}: {}", dir.string(), ec.message());
			}
		}

		inline bool isDirectoryEntry(const std::filesystem::directory_entry& entry)
		{
			std::error_code ec;
			return entry.is_directory(ec);
		}

		inline bool pathExists(const std::filesystem::path& p)
		{
			std::error_code ec;
			return std::filesystem::exists(p, ec);
		}

		// Rejects names Windows cannot store and anything that would escape the parent folder.
		inline bool isValidEntryName(const std::string& name)
		{
			if (name.empty() || name == "." || name == "..") return false;
			if (name.find_first_of("<>:\"/\\|?*") != std::string::npos) return false;
			for (unsigned char c : name)
			{
				if (c < 32) return false;
			}
			return name.back() != ' ' && name.back() != '.';
		}
	}
}
