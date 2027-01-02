// -*- Mode: C++ -*-
#ifndef FTX_CONTEST_MESSAGE_HPP
#define FTX_CONTEST_MESSAGE_HPP

#include <algorithm>
#include <string>
#include <vector>

extern "C" void ftx_ft8var_chkgrid_c (char const callsign[12], char const grid[12], int* lchkcall, int* lgvalid,
                                      int* lwrongcall);

namespace decodium
{
namespace ftx
{

// Is the square in the country of the callsign? The list of squares is the one the FT8 decoder
// already uses. A square taken by chance passes once in a hundred.
inline bool locator_in_country (std::string call, std::string grid)
{
  call.resize (12, ' ');
  grid.resize (12, ' ');
  int check = 0, valid = 0, wrong = 0;
  ftx_ft8var_chkgrid_c (call.data (), grid.data (), &check, &valid, &wrong);
  return valid && !wrong;
}

// WHAT THE STATIONS SEND IN A CONTEST, after the two callsigns: the forms that the protocol
// packs besides the locators and the reports of everyday.
enum class ContestMessage
{
  no,
  locator,   // "K1ABC W9XYZ R EN37", with a square of the country of W9XYZ
  report     // "579 MA", "R 559 0013", "6A WI", "R 17B EMA", "590003 IO91NP", with or without "TU;"
};

// The words of a message. The two callsigns are for the caller to check.
inline ContestMessage contest_message (std::vector<std::string> words)
{
  auto const digits = [] (std::string const& word) {
    return !word.empty () && std::all_of (word.begin (), word.end (), [] (char c) { return c >= '0' && c <= '9'; }); };
  auto const letters = [] (std::string const& word) {
    return !word.empty () && std::all_of (word.begin (), word.end (), [] (char c) { return c >= 'A' && c <= 'Z'; }); };
  auto const square = [&] (std::string const& word) {
    return word.size () == 4 && word[0] >= 'A' && word[0] <= 'R' && word[1] >= 'A' && word[1] <= 'R'
           && digits (word.substr (2)); };

  if (!words.empty () && words.front () == "TU;") words.erase (words.begin ());
  if (words.size () < 4 || words[0] == "CQ") return ContestMessage::no;
  std::string sender = words[1];
  bool const roger = words[2] == "R";
  words.erase (words.begin (), words.begin () + (roger ? 3 : 2));

  if (words.size () == 1)
    {
      sender.erase (std::remove_if (sender.begin (), sender.end (), [] (char c) { return c == '<' || c == '>'; }), sender.end ());
      return roger && square (words[0]) && locator_in_country (sender, words[0]) ? ContestMessage::locator
                                                                                : ContestMessage::no;
    }
  if (words.size () != 2) return ContestMessage::no;
  std::string const& first = words[0];
  std::string const& second = words[1];
  bool const place = letters (second) && (second.size () == 2 || second.size () == 3);
  bool const roundup = first.size () == 3 && first[0] == '5' && first[1] >= '2' && first[1] <= '9' && first[2] == '9'
                       && (place || (second.size () == 4 && digits (second)));
  bool const fieldDay = place && (first.size () == 2 || first.size () == 3) && first.back () >= 'A' && first.back () <= 'F'
                        && digits (first.substr (0, first.size () - 1));
  bool const vhf = first.size () == 6 && digits (first) && first[0] == '5' && second.size () == 6
                   && square (second.substr (0, 4)) && letters (second.substr (4));
  return roundup || fieldDay || vhf ? ContestMessage::report : ContestMessage::no;
}

}
}

#endif
