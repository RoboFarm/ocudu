// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-FileCopyrightText: Copyright (C) 2026 OCUDU contributors
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI

#include "file_test_utils.h"
#include "lib/ocudulog/sinks/file_sink.h"
#include "test_dummies.h"
#include "testing_helpers.h"

using namespace ocudulog;

static constexpr char log_filename[] = "file_sink_test.log";

static bool when_data_is_written_to_file_then_contents_are_valid()
{
  file_test_utils::scoped_file_deleter deleter(log_filename);
  file_sink file(log_filename, 0, false, false, std::unique_ptr<log_formatter>(new test_dummies::log_formatter_dummy));

  std::vector<std::string> entries;
  for (unsigned i = 0; i != 10; ++i) {
    std::string entry = "Test log entry - " + std::to_string(i) + '\n';
    file.write(detail::memory_buffer(entry));
    entries.push_back(entry);
  }

  file.flush();

  ASSERT_EQ(file_test_utils::file_exists(log_filename), true);
  ASSERT_EQ(file_test_utils::compare_file_contents(log_filename, entries), true);

  return true;
}

static bool test_end_of_file_mark()
{
  file_test_utils::scoped_file_deleter deleter(log_filename);
  auto                                 file = std::make_unique<file_sink>(
      log_filename, 0, true, false, std::unique_ptr<log_formatter>(new test_dummies::log_formatter_dummy));

  std::vector<std::string> entries;
  for (unsigned i = 0; i != 10; ++i) {
    std::string entry = "Test log entry - " + std::to_string(i) + '\n';
    file->write(detail::memory_buffer(entry));
    entries.push_back(entry);
  }
  file->flush();

  ASSERT_EQ(file_test_utils::file_exists(log_filename), true);
  ASSERT_EQ(file_test_utils::compare_file_contents(log_filename, entries), true);

  auto eof_entry = std::string("(END)") + '\n';
  entries.push_back(eof_entry);

  file.reset();

  ASSERT_EQ(file_test_utils::file_exists(log_filename), true);
  ASSERT_EQ(file_test_utils::compare_file_contents(log_filename, entries), true);

  return true;
}

/// A Test-Specific Subclass of file_sink. This subclass provides public access
/// to the data members of the parent class.
class file_sink_subclass : public file_sink
{
public:
  file_sink_subclass(std::string name, size_t max_size_, bool mark_eof_) :
    file_sink(std::move(name),
              max_size_,
              mark_eof_,
              false,
              std::unique_ptr<log_formatter>(new test_dummies::log_formatter_dummy))
  {
  }

  uint32_t get_num_of_files() const { return get_file_index(); }
};

static bool when_data_written_exceeds_size_threshold_then_new_file_is_created()
{
  std::string                          filename0 = file_utils::build_filename_with_index(log_filename, 0);
  std::string                          filename1 = file_utils::build_filename_with_index(log_filename, 1);
  std::string                          filename2 = file_utils::build_filename_with_index(log_filename, 2);
  file_test_utils::scoped_file_deleter deleter   = {filename0, filename1, filename2};

  file_sink_subclass file(log_filename, 5001, false);

  // Build a 1000 byte entry.
  std::string entry(1000, 'a');

  // Fill in the file with 5000 bytes, one byte less than the threshold.
  for (unsigned i = 0; i != 5; ++i) {
    file.write(detail::memory_buffer(entry));
  }
  file.flush();

  // Only one file should exist.
  ASSERT_EQ(file.get_num_of_files(), 1);

  // Trigger a file rotation.
  file.write(detail::memory_buffer(entry));
  file.flush();

  // A second file should be created.
  ASSERT_EQ(file.get_num_of_files(), 2);

  // Fill in the second file with 4000 bytes, one byte less than the threshold.
  for (unsigned i = 0; i != 4; ++i) {
    file.write(detail::memory_buffer(entry));
  }
  file.flush();

  // Two files should exist, third should not be created yet.
  ASSERT_EQ(file.get_num_of_files(), 2);

  // Trigger a file rotation.
  file.write(detail::memory_buffer(entry));
  file.flush();

  // Three files should exist.
  ASSERT_EQ(file.get_num_of_files(), 3);

  return true;
}

static bool when_max_files_is_set_then_files_are_rotated_in_a_ring()
{
  std::string                          filename0 = file_utils::build_filename_with_index(log_filename, 0);
  std::string                          filename1 = file_utils::build_filename_with_index(log_filename, 1);
  std::string                          filename2 = file_utils::build_filename_with_index(log_filename, 2);
  std::string                          filename3 = file_utils::build_filename_with_index(log_filename, 3);
  file_test_utils::scoped_file_deleter deleter   = {filename0, filename1, filename2, filename3};

  file_sink file(
      log_filename, 5001, false, false, std::unique_ptr<log_formatter>(new test_dummies::log_formatter_dummy), 3);

  // Write 4 files worth of 1000 byte entries, each file tagged with its own character.
  for (char tag : {'a', 'b', 'c', 'd'}) {
    std::string entry(999, tag);
    entry += '\n';
    for (unsigned i = 0; i != 5; ++i) {
      file.write(detail::memory_buffer(entry));
    }
  }
  file.flush();

  // Only 3 files are kept: the current one with the base name and the 2 previous ones, the oldest is discarded.
  ASSERT_EQ(file_test_utils::file_exists(filename3), false);
  ASSERT_EQ(file_test_utils::compare_file_contents(filename0, std::vector<std::string>(5, std::string(999, 'd') + '\n')),
            true);
  ASSERT_EQ(file_test_utils::compare_file_contents(filename1, std::vector<std::string>(5, std::string(999, 'c') + '\n')),
            true);
  ASSERT_EQ(file_test_utils::compare_file_contents(filename2, std::vector<std::string>(5, std::string(999, 'b') + '\n')),
            true);

  return true;
}

static bool when_max_files_is_one_then_file_is_recreated()
{
  std::string                          filename0 = file_utils::build_filename_with_index(log_filename, 0);
  std::string                          filename1 = file_utils::build_filename_with_index(log_filename, 1);
  file_test_utils::scoped_file_deleter deleter   = {filename0, filename1};

  file_sink file(
      log_filename, 5001, false, false, std::unique_ptr<log_formatter>(new test_dummies::log_formatter_dummy), 1);

  std::string old_entry = std::string(999, 'a') + '\n';
  for (unsigned i = 0; i != 5; ++i) {
    file.write(detail::memory_buffer(old_entry));
  }
  std::string new_entry = std::string(999, 'b') + '\n';
  file.write(detail::memory_buffer(new_entry));
  file.flush();

  ASSERT_EQ(file_test_utils::file_exists(filename1), false);
  ASSERT_EQ(file_test_utils::compare_file_contents(filename0, {new_entry}), true);

  return true;
}

int main()
{
  TEST_FUNCTION(when_data_is_written_to_file_then_contents_are_valid);
  TEST_FUNCTION(test_end_of_file_mark);
  TEST_FUNCTION(when_data_written_exceeds_size_threshold_then_new_file_is_created);
  TEST_FUNCTION(when_max_files_is_set_then_files_are_rotated_in_a_ring);
  TEST_FUNCTION(when_max_files_is_one_then_file_is_recreated);

  return 0;
}
