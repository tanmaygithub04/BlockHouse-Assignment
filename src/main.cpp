/**
 * High-Performance Market Data Reconstruction Engine
 * Transforms Market-by-Order (MBO) events into Market-by-Price (MBP-10) snapshots
 * 
 * Key Design Principles:
 * - Zero-copy I/O operations where possible
 * - Minimal memory allocations during processing
 * - Optimized for high-frequency data processing
 */

#include "orderbook.h"
#include <iostream>
#include <fstream>
#include <chrono>
#include <vector>
#include <cstring>

namespace MarketDataEngine {

/**
 * High-performance buffered stream writer for CSV output
 * Uses large internal buffer to minimize system calls
 * Automatically handles buffer overflow and flushing
 */
class StreamWriter {
private:
    static constexpr size_t kBufferCapacity = 1024 * 1024; // 1MB buffer for optimal I/O
    std::vector<char> write_buffer_;
    size_t current_position_ = 0;
    std::ofstream& destination_stream_;
    
public:
    explicit StreamWriter(std::ofstream& output_stream) 
        : write_buffer_(kBufferCapacity), destination_stream_(output_stream) {
        write_buffer_.reserve(kBufferCapacity);
    }
    
    ~StreamWriter() {
        FlushBuffer();
    }
    
    // Write a complete line to the buffer (adds newline automatically)
    void WriteLine(const std::string& content) {
        const size_t required_space = content.length() + 1; // +1 for newline
        
        // Flush buffer if insufficient space remains
        if (current_position_ + required_space > kBufferCapacity) {
            FlushBuffer();
        }
        
        // Fast memory copy directly into buffer
        std::memcpy(write_buffer_.data() + current_position_, content.c_str(), content.length());
        current_position_ += content.length();
        write_buffer_[current_position_++] = '\n';
    }
    
    // Force write all buffered data to disk
    void FlushBuffer() {
        if (current_position_ > 0) {
            destination_stream_.write(write_buffer_.data(), current_position_);
            current_position_ = 0;
        }
    }
};

/**
 * Comprehensive performance and processing metrics collector
 * Tracks all aspects of the reconstruction process for analysis
 */
struct ProcessingMetrics {
    // Input processing counters
    size_t lines_read_total = 0;
    size_t events_processed_count = 0;
    size_t mbp_snapshots_created = 0;
    
    // Market event type breakdown (for debugging and analysis)
    size_t order_additions = 0;
    size_t order_modifications = 0;
    size_t order_cancellations = 0;
    size_t trade_executions = 0;
    size_t order_fills = 0;
    size_t book_clears = 0;
    
    // Generate detailed processing report
    void DisplayProcessingSummary() const {
        std::cout << "\n=== PROCESSING SUMMARY ===\n"
                  << "Input Analysis:\n"
                  << "  • Total data lines: " << lines_read_total << "\n"
                  << "  • Market events: " << events_processed_count << "\n"
                  << "  • Output snapshots: " << mbp_snapshots_created << "\n\n"
                  << "Event Type Distribution:\n"
                  << "  • Order Adds (A): " << order_additions << "\n"
                  << "  • Order Mods (M): " << order_modifications << "\n"
                  << "  • Cancellations (C): " << order_cancellations << "\n"
                  << "  • Trade Events (T): " << trade_executions << "\n"
                  << "  • Fill Events (F): " << order_fills << "\n"
                  << "  • Book Clears (R): " << book_clears << "\n";
    }
};

} // namespace MarketDataEngine

/**
 * Application entry point for market data reconstruction
 * Processes command line arguments and coordinates the entire pipeline
 */
int main(int argc, char* argv[]) {
    // Validate command line arguments
    if (argc != 2) {
        std::cerr << "Error: Invalid arguments\n"
                  << "Usage: " << argv[0] << " <input_mbo_file.csv>\n"
                  << "Example: " << argv[0] << " data/mbo.csv\n";
        return 1;
    }
    
    // Configuration constants
    const char* source_mbo_file = argv[1];
    const char* target_mbp_file = "mbp.csv";
    
    // Display processing pipeline information
    std::cout << "\n🔄 MARKET DATA RECONSTRUCTION PIPELINE\n"
              << "=======================================\n"
              << "Source (MBO): " << source_mbo_file << "\n"
              << "Target (MBP): " << target_mbp_file << "\n"
              << "Depth Level: 10 (MBP-10)\n\n";
    
    // Initialize high-precision performance timer
    const auto pipeline_start_time = std::chrono::high_resolution_clock::now();
    
    // Initialize file I/O streams with optimized settings
    std::ifstream mbo_input_stream(source_mbo_file);
    if (!mbo_input_stream.is_open()) {
        std::cerr << "❌ Error: Cannot access input file: " << source_mbo_file << "\n";
        return 1;
    }
    
    std::ofstream mbp_output_stream(target_mbp_file);
    if (!mbp_output_stream.is_open()) {
        std::cerr << "❌ Error: Cannot create output file: " << target_mbp_file << "\n";
        return 1;
    }
    
    // Initialize core processing components
    MarketMicrostructure::MarketReconstructionEngine market_book_engine;  // Core orderbook reconstruction engine
    MarketDataEngine::StreamWriter csv_writer(mbp_output_stream);  // High-performance CSV writer
    MarketDataEngine::ProcessingMetrics processing_stats;  // Comprehensive metrics collector
    
    // Initialize output with proper MBP-10 CSV header format
    csv_writer.WriteLine(MarketMicrostructure::CSVDataProcessor::GenerateMBPHeader());
    
    // Core event processing pipeline
    std::string current_line;
    bool header_line_processed = false;
    bool initial_clear_handled = false;
    uint64_t previous_timestamp = 0;
    
    std::cout << "🚀 Starting event-by-event processing...\n";
    
    // Main processing loop - read and process each MBO event
    while (std::getline(mbo_input_stream, current_line)) {
        processing_stats.lines_read_total++;
        
        // Skip CSV header row (first line)
        if (!header_line_processed) {
            header_line_processed = true;
            continue;
        }
        
        // Filter out empty or malformed lines
        if (current_line.empty()) {
            continue;
        }
        
        // Parse MBO event from CSV line into structured data
        MarketMicrostructure::MarketEvent market_event;
        if (!MarketMicrostructure::CSVDataProcessor::ParseMBOEventLine(current_line, market_event)) {
            std::cerr << "⚠️ Parse warning: Skipping malformed line " 
                      << processing_stats.lines_read_total << ": " << current_line << "\n";
            continue;
        }
        
        // Update processing metrics for analysis
        processing_stats.events_processed_count++;
        switch (market_event.event_action) {
            case 'A': processing_stats.order_additions++; break;
            case 'M': processing_stats.order_modifications++; break;
            case 'C': processing_stats.order_cancellations++; break;
            case 'T': processing_stats.trade_executions++; break;
            case 'F': processing_stats.order_fills++; break;
            case 'R': processing_stats.book_clears++; break;
        }
        
        // Special handling for initial Clear (R) action - process but still generate output
        if (!initial_clear_handled && market_event.event_action == 'R') {
            initial_clear_handled = true;
            market_book_engine.ProcessMarketEvent(market_event);
            MarketMicrostructure::MarketBookSnapshot book_snapshot = market_book_engine.GenerateBookSnapshot(market_event, processing_stats.events_processed_count - 1);
            csv_writer.WriteLine(MarketMicrostructure::CSVDataProcessor::FormatMBPSnapshotLine(book_snapshot));
            processing_stats.mbp_snapshots_created++;
            previous_timestamp = market_event.nanosecond_timestamp;
            continue;
        }
        
        // Apply event to orderbook reconstruction engine
        market_book_engine.ProcessMarketEvent(market_event);
        
        // Generate MBP-10 snapshot only when timestamp changes (optimization)
        if (market_event.nanosecond_timestamp != previous_timestamp) {
            MarketMicrostructure::MarketBookSnapshot book_snapshot = market_book_engine.GenerateBookSnapshot(market_event, processing_stats.events_processed_count - 1);
            csv_writer.WriteLine(MarketMicrostructure::CSVDataProcessor::FormatMBPSnapshotLine(book_snapshot));
            processing_stats.mbp_snapshots_created++;
            previous_timestamp = market_event.nanosecond_timestamp;
        }
        
        // Progress reporting for long-running processing
        if (processing_stats.events_processed_count % 100000 == 0) {
            std::cout << "📊 Processing progress: " << processing_stats.events_processed_count 
                      << " events completed...\n";
        }
    }
    
    // Ensure all buffered data is written to disk
    csv_writer.FlushBuffer();
    
    // Properly close file streams
    mbo_input_stream.close();
    mbp_output_stream.close();
    
    // Calculate total processing time with high precision
    const auto pipeline_end_time = std::chrono::high_resolution_clock::now();
    const auto total_duration = std::chrono::duration_cast<std::chrono::milliseconds>(
        pipeline_end_time - pipeline_start_time);
    
    // Display comprehensive results and performance analysis
    std::cout << "\n✅ RECONSTRUCTION PIPELINE COMPLETED\n";
    processing_stats.DisplayProcessingSummary();
    
    std::cout << "\n=== PERFORMANCE ANALYSIS ===\n"
              << "Execution Time: " << total_duration.count() << " ms\n"
              << "Processing Rate: " 
              << (processing_stats.events_processed_count * 1000.0 / total_duration.count()) 
              << " events/second\n"
              << "Average Latency: " 
              << (total_duration.count() * 1000.0 / processing_stats.events_processed_count) 
              << " μs/event\n\n"
              << "🎯 Output file ready: " << target_mbp_file << "\n";
    
    return 0;
}