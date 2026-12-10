#ifndef __GICAME__DYNLIBRARY_H__
#define __GICAME__DYNLIBRARY_H__


#include "../common.h"
#include "../utils/NotCopyable.h"
#include <string>
#include <type_traits>
#include <new>
#include <filesystem>


namespace Gicame::Os {

	class DynLibraryHandler {

		NOT_COPYABLE(DynLibraryHandler)

	private:   // Private types
		using NativeHandle = void*;

	private:   // Private data memebers
		NativeHandle nativeHandle;
		bool unloadOnDestruction;
		bool owned;  // Loaded by load(), not attached by open()

	private:   // Private methods
		[[noreturn]] void xLibraryNotLoaded();
		
	public:    // Public methods
		GICAME_API DynLibraryHandler() noexcept;
		GICAME_API DynLibraryHandler(DynLibraryHandler&& other) noexcept;
		GICAME_API DynLibraryHandler& operator=(DynLibraryHandler&& other) noexcept;
		GICAME_API ~DynLibraryHandler();

		/**
		 * @brief Load the library (throws if this handler already holds one, or if the library is
		 *        already in the process: attach to it with open() instead)
		 *
		 * Once any handler has opened the library with open(), it stays pinned in the process: a
		 * later load() of it throws even after this handler unloaded it.
		 * @return false if the system cannot load it
		 */
		GICAME_API bool load(const std::filesystem::path& libPath);

		/**
		 * @brief Attach to a library already in the process (e.g. loaded by the dynamic linker at
		 *        start-up) without loading it (throws if this handler already holds one)
		 *
		 * The library is pinned: it stays in the process until the process ends, whoever loaded
		 * it. This handler never unloads it, whatever setUnloadOnDestruction() says.
		 * @return false if the library is not in the process
		 */
		GICAME_API bool open(const std::string& libName);

		/**
		 * @brief Whether the library is already in the process, to choose between open() and load()
		 *
		 * The path is resolved as load() and open() do. Another thread may still load the library
		 * right after the check.
		 */
		GICAME_API static bool isInProcess(const std::filesystem::path& libPath);

		GICAME_API bool isLoaded() const noexcept;

		/**
		 * @brief Unload the library now (nothing happens if it is not loaded)
		 *
		 * Symbols taken from it are no longer valid afterwards. A library attached with open() is
		 * only let go, not unloaded. A library loaded here but also opened by another handler is
		 * pinned: it stays in the process, so that handler keeps working.
		 */
		GICAME_API void unload() noexcept;

		GICAME_API void* getSymbolAddress(const char* symbolName);

		/**
		 * @brief Set whether the library is unloaded on destruction (default: false)
		 *
		 * Unloading invalidates the symbols taken from the library: enable it only when none of
		 * them outlives this object. No effect on a library attached with open().
		 */
		GICAME_API void setUnloadOnDestruction(bool uod) noexcept;

		template <typename T, typename = std::enable_if_t<std::is_pointer_v<T>>>
		inline T getSymbol(const char* symbolName) {
			return std::launder(reinterpret_cast<T>(getSymbolAddress(symbolName)));
		}

	};

};


#endif
