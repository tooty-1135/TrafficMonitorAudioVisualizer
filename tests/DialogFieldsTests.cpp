#include "TestFramework.h"

#include "DialogFields.h"

using namespace av;

TEST_CASE("DialogFields: combo items split on '|'")
{
    CHECK(SplitComboItems(L"") == std::vector<std::wstring>{});
    CHECK(SplitComboItems(L"自動") == std::vector<std::wstring>{ L"自動" });
    CHECK((SplitComboItems(L"15 FPS|30 FPS|60 FPS") == std::vector<std::wstring>{ L"15 FPS", L"30 FPS", L"60 FPS" }));
    CHECK((SplitComboItems(L"a||b") == std::vector<std::wstring>{ L"a", L"", L"b" }));
}

TEST_CASE("DialogFields: integer fields check the range and reject junk")
{
    CHECK(ParseIntField(L"20", limits::kMarqueeSpeed) == 20);
    CHECK(ParseIntField(L"  5 ", limits::kMarqueeSpeed) == 5);
    CHECK(ParseIntField(L"200", limits::kMarqueeSpeed) == 200);
    CHECK(!ParseIntField(L"4", limits::kMarqueeSpeed));
    CHECK(!ParseIntField(L"201", limits::kMarqueeSpeed));
    CHECK(!ParseIntField(L"", limits::kMarqueeSpeed));
    CHECK(!ParseIntField(L"20px", limits::kMarqueeSpeed));
    CHECK(!ParseIntField(L"2.5", limits::kMarqueeSpeed));
    CHECK(!ParseIntField(L"99999999999999999999", limits::kTextMaxWidth));
}

TEST_CASE("DialogFields: decimal fields accept negatives and the Unicode minus sign")
{
    CHECK(ParseDoubleField(L"1.5", limits::kMarqueePause) == 1.5);
    CHECK(ParseDoubleField(L"0", limits::kMarqueePause) == 0.0);
    CHECK(ParseDoubleField(L"-70", limits::kNoiseFloorDb) == -70.0);
    CHECK(ParseDoubleField(L"\u221260", limits::kSilenceThresholdDb) == -60.0);
    CHECK(!ParseDoubleField(L"-29", limits::kNoiseFloorDb));
    CHECK(!ParseDoubleField(L"10.5", limits::kMarqueePause));
    CHECK(!ParseDoubleField(L"abc", limits::kGain));
    CHECK(!ParseDoubleField(L"nan", limits::kGain));
    CHECK(!ParseDoubleField(L"1,5", limits::kGain));
}

TEST_CASE("DialogFields: decimals are shown without trailing zeros")
{
    CHECK(FormatDoubleField(1.5) == L"1.5");
    CHECK(FormatDoubleField(2.0) == L"2");
    CHECK(FormatDoubleField(-70.0) == L"-70");
    CHECK(FormatDoubleField(0.1) == L"0.1");
    CHECK(FormatDoubleField(2.25) == L"2.25");
    CHECK(FormatDoubleField(-0.001) == L"0");
    // 顯示後再解析要得到同一個值（套用後重新載入不會讓欄位變成不合法）
    CHECK(ParseDoubleField(FormatDoubleField(limits::kGain.lo), limits::kGain) == limits::kGain.lo);
}

TEST_CASE("DialogFields: frame rate choices")
{
    CHECK(FpsToIndex(15) == 0);
    CHECK(FpsToIndex(30) == 1);
    CHECK(FpsToIndex(60) == 2);
    CHECK(FpsToIndex(45) == 1);
    CHECK(IndexToFps(0) == 15);
    CHECK(IndexToFps(2) == 60);
    CHECK(IndexToFps(7) == 30);
}
