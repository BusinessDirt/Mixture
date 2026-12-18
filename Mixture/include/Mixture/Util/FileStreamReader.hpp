#pragma once

/**
 * @file FileStreamReader.hpp
 * @brief Utility class for reading files.
 */

#include "Mixture/Core/Base.hpp"

#include <fstream>
#include <expected>
#include <string>
#include <system_error>
#include <vector>

#if !defined(__cpp_lib_expected) || __cpp_lib_expected < 202202L
#error "FileStreamReader requires a C++23 standard library with std::expected"
#endif

namespace Mixture
{

    /**
     * @brief Wrapper around std::ifstream or a memory buffer for reading files.
     */
    class FileStreamReader
    {
    public:
        /**
         * @brief Constructs a FileStreamReader for the specified file.
         * 
         * @param path Path to the file to read.
         */
        FileStreamReader(const std::filesystem::path& path);

        /**
         * @brief Checks if the file stream is currently open.
         * 
         * @return true If open.
         */
        bool IsOpen() const { return m_Stream.is_open(); }

        /**
         * @brief Reads the entire file content into a vector.
         * 
         * @param buffer The destination buffer.
         */
        bool ReadBuffer(Vector<char>& buffer);
        
        /**
         * @brief Reads a specific number of bytes into a raw pointer.
         * 
         * @param dest Destination memory address.
         * @param size Number of bytes to read.
         * @return true If read was successful.
         */
        bool ReadRaw(void* dest, size_t size);
        
        /**
         * @brief Gets the total size of the file in bytes.
         * 
         * @return size_t File size.
         */
        size_t GetFileSize();

        /** Read a bounded text record, accepting CRLF and a final line without LF.
         * Returns result_out_of_range at clean EOF. Stop reading on any error.
         */
        std::expected<std::string, std::errc> ReadLine(size_t maxBytes);

    private:
        std::ifstream m_Stream;
    };
}
