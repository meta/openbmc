#pragma once
// Bounds-checked little-endian cursor over a CCI payload, like libpldm's
// msgbuf. Private to the record decoders. Read fields in spec-table order; the first
// out-of-bounds read fails the reader, so check complete() once at the end.

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace cxl::detail {

class MsgReader {
  public:
    /** @brief Start reading at the first byte of buf.
     *  @param[in] buf Payload bytes.
     *  @param[in] base Spec offset of buf[0], so offsets in expectOffset()
     *                  and in comments can be written as printed in the spec
     *                  table.
     */
    explicit MsgReader(std::span<const uint8_t> buf, std::size_t base = 0) :
        buf_(buf), base_(base)
    {}

    /** @brief Read a little-endian integer of exactly sizeof(Wire) bytes.
     *         Wire cannot be deduced, so every call states the width it
     *         reads.
     *  @param[out] dst Destination; left untouched if the read fails.
     */
    template <std::integral Wire, typename Dst>
        requires(std::integral<Dst> || std::is_enum_v<Dst>)
    void extract(Dst& dst)
    {
        using U = std::make_unsigned_t<Wire>;
        const auto b = take(sizeof(Wire));
        if (b.empty())
            return;
        U v = 0;
        for (std::size_t i = 0; i < sizeof(Wire); ++i)
            v = static_cast<U>(v | (static_cast<U>(b[i]) << (8 * i)));
        dst = static_cast<Dst>(static_cast<Wire>(v));
    }

    /** @brief Read a 24-bit little-endian field.
     *  @param[out] dst Destination; left untouched if the read fails.
     */
    void extract24(uint32_t& dst)
    {
        const auto b = take(3);
        if (!b.empty())
            dst = b[0] | (b[1] << 8) | (static_cast<uint32_t>(b[2]) << 16);
    }

    /** @brief Copy N bytes as they are (UUIDs, component IDs, strings).
     *  @param[out] dst Destination; left untouched if the read fails.
     */
    template <std::size_t N>
    void extractBytes(std::array<uint8_t, N>& dst)
    {
        const auto b = take(N);
        for (std::size_t i = 0; i < b.size(); ++i)
            dst[i] = b[i];
    }

    /// Next n bytes as a view; empty (and the reader fails) if short.
    std::span<const uint8_t> bytes(std::size_t n)
    {
        return take(n);
    }

    /// Skip n reserved bytes.
    void skip(std::size_t n)
    {
        take(n);
    }

    /** @brief A reader over the next n bytes (one fixed-size array entry).
     *         If they are not there both readers fail.
     *  @param[in] n Number of bytes.
     *  @param[in] base Spec offset of the first of them, for the new reader.
     *  @return The new reader.
     */
    MsgReader sub(std::size_t n, std::size_t base = 0)
    {
        const auto b = take(n);
        MsgReader r(b, base);
        r.ok_ = ok_;
        return r;
    }

    /** @brief Fail unless the cursor is at spec offset off: catches a
     *         skipped or mis-sized field in the read sequence.
     *  @param[in] off Expected spec offset.
     */
    void expectOffset(std::size_t off)
    {
        if (offset() != off)
            ok_ = false;
    }

    /// Current spec offset: base plus the bytes read so far.
    std::size_t offset() const
    {
        return base_ + pos_;
    }

    /// Bytes left after the cursor; 0 once the reader has failed.
    std::size_t remaining() const
    {
        return ok_ ? buf_.size() - pos_ : 0;
    }

    /// Every read was in bounds. Trailing bytes are allowed: newer spec
    /// revisions append fields to fixed-format responses.
    [[nodiscard]] bool complete() const
    {
        return ok_;
    }

    /// In bounds and nothing left over, for content-sized responses
    /// (header + count x size).
    [[nodiscard]] bool completeConsumed() const
    {
        return ok_ && pos_ == buf_.size();
    }

    /// Trailing bytes a complete() decoder did not read.
    std::size_t unparsed() const
    {
        return remaining();
    }

  private:
    std::span<const uint8_t> take(std::size_t n)
    {
        if (!ok_ || buf_.size() - pos_ < n)
        {
            ok_ = false;
            return {};
        }
        const auto s = buf_.subspan(pos_, n);
        pos_ += n;
        return s;
    }

    std::span<const uint8_t> buf_;
    std::size_t base_;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

} // namespace cxl::detail
