/**
 * Author: Reza A Tabrizi
 * Email: Rtabrizi03@gmail.com
 */


#pragma once

#include <cstdint>
#include <cstring>
#include <functional>
#include <atomic>
#include <memory>
#include <new>


using BlockVersion = uint32_t;
using MessageSize = uint32_t;
using WriteCallback = std::function<void(uint8_t* data)>;

struct Block
{
    // Local block versions reduce contention for the queue
    std::atomic<BlockVersion> mVersion{0};
    // Size of the data
    std::atomic<MessageSize> mSize{0};
    // 64 byte buffer
    alignas(std::hardware_destructive_interference_size) uint8_t mData[64]{};
};

struct Header
{
    // Block count
    alignas(std::hardware_destructive_interference_size) std::atomic<uint64_t> mBlockCounter {0};
};


class SPMC_Q {
public:
    SPMC_Q(size_t sz)
        : mSz(sz),
          mMask((sz > 0 && (sz & (sz - 1)) == 0) ? (sz - 1) : 0),
          mBlocks(std::make_unique<Block[]>(sz)){}
    ~SPMC_Q()=default;

    template <typename Callback = WriteCallback>
    void Write(MessageSize size, Callback c){
        // Single-producer advance without atomic RMW; bitmask when capacity is a power of two.
        const uint64_t rawIndex = mHeader.mBlockCounter.load(std::memory_order_relaxed);
        mHeader.mBlockCounter.store(rawIndex + 1, std::memory_order_relaxed);
        const uint64_t blockIndex = mMask ? (rawIndex & mMask) : (rawIndex % mSz);
        Block &block = mBlocks[blockIndex];

        const BlockVersion prevVersion = block.mVersion.load(std::memory_order_acquire);
        BlockVersion currentVersion = prevVersion + 1;
        // If the block has been written to before, it has an odd version
        // we need to make its version even before writing begins to indicate that writing is in progress
        if ((prevVersion & 1u) != 0){
            // make the version even
            block.mVersion.store(currentVersion, std::memory_order_release);
            // store the newVersion used for after the writing is done
            currentVersion++;
        }
        // store the size
        block.mSize.store(size, std::memory_order_release);
        // perform write using the callback function
        c(block.mData);
        // store the new odd version
        block.mVersion.store(currentVersion, std::memory_order_release);
    }

    bool Read (uint64_t blockIndex, uint8_t* data, MessageSize& size) const {
        // Block
        Block &block = mBlocks[blockIndex];
        // Block version
        const BlockVersion version = block.mVersion.load(std::memory_order_acquire);
        // Read when version is odd
        if((version & 1u) != 0){
            // Size of the data
            size = block.mSize.load(std::memory_order_acquire);
            // Perform the read
            std::memcpy(data, block.mData, size);
            // Indicate that a read has occurred by adding a 2 to the version
            // However do not block subsequent reads
            block.mVersion.store(version + 2, std::memory_order_release);
            return true;
        }
        return false;
    }

    size_t size () const {
        return mSz;
    }

private:
    Header mHeader;
    size_t mSz;
    size_t mMask;
    std::unique_ptr<Block[]> mBlocks;
};
