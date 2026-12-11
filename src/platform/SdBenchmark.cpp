#include "common/AppProfile.h"

#if ENABLE_SD_BENCHMARK
#include "platform/SdBenchmark.h"

#include <algorithm>

namespace
{
constexpr uint32_t kBlockBytes = 512;
constexpr uint32_t kBlocks = 2048;
constexpr uint32_t kRandomReads = 128;
constexpr uint32_t kSaveWrites = 32;
constexpr char kScratchPath[] = "/SDBENCH.TMP";

struct Transfer
{
    uint32_t blocks = 0;
    uint32_t totalUs = 0;
    uint32_t maxUs = 0;
    uint32_t p95Us = 0;

    void record(uint32_t us)
    {
        ++blocks;
        totalUs += us;
        maxUs = std::max(maxUs, us);
    }

    uint32_t kibPerSecond() const
    {
        return totalUs ? blocks * (1000000U / 2) / totalUs : 0;
    }
};

struct Result
{
    Transfer write, read, randomRead, saveWrite;
    uint32_t bulkSyncUs = 0;
    uint32_t badBlocks = 0;
    uint32_t sdError = 0;
    uint32_t sdErrorData = 0;
    const char *failure = nullptr;
};

uint32_t pattern(uint32_t block, uint32_t word)
{
    return (block * 0x9e3779b9U) ^ (word * 0x85ebca6bU);
}

bool matches(const uint32_t *data, uint32_t block)
{
    for (uint32_t word = 0; word < kBlockBytes / sizeof(*data); ++word)
        if (data[word] != pattern(block, word)) return false;
    return true;
}

uint32_t blockAt(uint32_t index)
{
    return (977 * index + 631) % kBlocks;
}

uint32_t p95(uint32_t *samples, uint32_t count)
{
    if (!count) return 0;
    std::sort(samples, samples + count);
    return samples[(count * 95 + 99) / 100 - 1];
}

const char *measure(SdFat &sd, File &file, Result &result)
{
    uint32_t data[kBlockBytes / sizeof(uint32_t)];
    uint32_t samples[kRandomReads];
    for (uint32_t block = 0; block < kBlocks; ++block)
    {
        for (uint32_t word = 0; word < kBlockBytes / sizeof(*data); ++word)
            data[word] = pattern(block, word);
        const uint32_t start = micros();
        if (file.write(reinterpret_cast<const uint8_t *>(data), sizeof(data)) != sizeof(data))
            return "seq_write";
        result.write.record(micros() - start);
    }

    const uint32_t syncStart = micros();
    if (!file.sync()) return "bulk_sync";
    result.bulkSyncUs = micros() - syncStart;
    result.write.totalUs += result.bulkSyncUs;
    if (!file.close()) return "write_close";

    file = sd.open(kScratchPath, O_RDONLY);
    if (!file) return "read_open";
    for (uint32_t block = 0; block < kBlocks; ++block)
    {
        const uint32_t start = micros();
        if (file.read(data, sizeof(data)) != sizeof(data)) return "seq_read";
        result.read.record(micros() - start);
        if (!matches(data, block)) ++result.badBlocks;
    }
    if (result.badBlocks) return "seq_verify";
    for (uint32_t index = 0; index < kRandomReads; ++index)
    {
        const uint32_t block = blockAt(index);
        const uint32_t start = micros();
        if (!file.seekSet(block * kBlockBytes) || file.read(data, sizeof(data)) != sizeof(data))
        {
            result.randomRead.p95Us = p95(samples, index);
            return "random_read";
        }
        samples[index] = micros() - start;
        result.randomRead.record(samples[index]);
        if (!matches(data, block)) ++result.badBlocks;
    }
    result.randomRead.p95Us = p95(samples, kRandomReads);
    if (result.badBlocks) return "random_verify";
    if (!file.close()) return "read_close";

    file = sd.open(kScratchPath, O_RDWR);
    if (!file) return "save_open";
    for (uint32_t index = 0; index < kSaveWrites; ++index)
    {
        const uint32_t block = blockAt(index);
        for (uint32_t word = 0; word < kBlockBytes / sizeof(*data); ++word)
            data[word] = pattern(block + kBlocks, word);
        const uint32_t start = micros();
        if (!file.seekSet(block * kBlockBytes) ||
            file.write(reinterpret_cast<const uint8_t *>(data), sizeof(data)) != sizeof(data) ||
            !file.sync())
        {
            result.saveWrite.p95Us = p95(samples, index);
            return "save_write_sync";
        }
        samples[index] = micros() - start;
        result.saveWrite.record(samples[index]);
    }
    result.saveWrite.p95Us = p95(samples, kSaveWrites);
    if (!file.close()) return "save_close";

    file = sd.open(kScratchPath, O_RDONLY);
    if (!file) return "verify_open";
    for (uint32_t index = 0; index < kSaveWrites; ++index)
    {
        const uint32_t block = blockAt(index);
        if (!file.seekSet(block * kBlockBytes) || file.read(data, sizeof(data)) != sizeof(data))
            return "save_readback";
        if (!matches(data, block + kBlocks)) ++result.badBlocks;
    }
    return result.badBlocks ? "save_verify" : nullptr;
}

bool writeReport(SdFat &sd, const Result &result, uint32_t initUs, bool cleanupOk, char *path)
{
    for (unsigned index = 0; index < 100; ++index)
    {
        path[6] = '0' + index / 10;
        path[7] = '0' + index % 10;
        if (sd.exists(path)) continue;
        File report = sd.open(path, O_WRONLY | O_CREAT | O_EXCL);
        if (!report) return false;

        static const char header[] =
            "status,init_us,block_bytes,seq_blocks,random_reads,save_writes,"
            "write_blocks,write_kib_s,write_max_us,bulk_sync_us,"
            "read_blocks,read_kib_s,read_max_us,"
            "random_done,random_p95_us,random_max_us,save_done,save_p95_us,save_max_us,"
            "bad_blocks,sd_error,sd_error_data,cleanup_ok\r\n";
        const unsigned long values[] = {
            initUs, kBlockBytes, kBlocks, kRandomReads, kSaveWrites,
            result.write.blocks, result.write.kibPerSecond(), result.write.maxUs, result.bulkSyncUs,
            result.read.blocks, result.read.kibPerSecond(), result.read.maxUs, result.randomRead.blocks,
            result.randomRead.p95Us, result.randomRead.maxUs,
            result.saveWrite.blocks, result.saveWrite.p95Us, result.saveWrite.maxUs,
            result.badBlocks, result.sdError, result.sdErrorData, cleanupOk};
        bool wrote = report.print(header) == sizeof(header) - 1 &&
            report.print(result.failure ? result.failure : "PASS") != 0;
        for (const unsigned long value : values)
        {
            if (!wrote) break;
            wrote = report.print(',') == 1 && report.print(value) != 0;
        }
        wrote = wrote && report.print("\r\n") == 2 && !report.getWriteError();
        const bool closed = report.close();
        if (!wrote || !closed) sd.remove(path);
        return wrote && closed;
    }
    return false;
}

void printMetric(Adafruit_ST7735 &display, const char *label, uint32_t value)
{
    display.print(label);
    display.println(value);
}
}

void runSdBenchmark(SdFat &sd, Adafruit_ST7735 &display, uint32_t initUs)
{
    display.setTextSize(1);
    display.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
    display.setCursor(4, 8);
    display.println("SD benchmark");
    display.println("Testing... keep power");

    Result result;
    File file = sd.open(kScratchPath, O_WRONLY | O_CREAT | O_EXCL);
    const bool ownsScratch = bool(file);
    if (ownsScratch) result.failure = measure(sd, file, result);
    else result.failure = sd.exists(kScratchPath) ? "scratch_exists" : "scratch_create";
    if (result.failure)
    {
        result.sdError = sd.sdErrorCode();
        result.sdErrorData = sd.sdErrorData();
    }
    if (file && !file.close() && !result.failure) result.failure = "verify_close";
    const bool cleanupOk = !ownsScratch || sd.remove(kScratchPath);
    if (!cleanupOk && !result.failure) result.failure = "scratch_remove";

    char path[] = "/SDBEN00.CSV";
    const bool saved = writeReport(sd, result, initUs, cleanupOk, path);
    display.fillScreen(ST77XX_BLACK);
    display.setCursor(4, 8);
    display.println(result.failure ? result.failure : "SD test PASS");
    if (!result.failure)
    {
        printMetric(display, "Read KiB/s ", result.read.kibPerSecond());
        printMetric(display, "Write KiB/s ", result.write.kibPerSecond());
        printMetric(display, "Random p95 us ", result.randomRead.p95Us);
        printMetric(display, "Save p95 us ", result.saveWrite.p95Us);
    }
    else
    {
        printMetric(display, "Bad blocks ", result.badBlocks);
        printMetric(display, "SD error ", result.sdError);
        if (!cleanupOk || !ownsScratch) display.println("Check SDBENCH.TMP");
    }
    display.println(saved ? path + 1 : "CSV not saved");
    display.println("Restart to exit");
}
#endif
