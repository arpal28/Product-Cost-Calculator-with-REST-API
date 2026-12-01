#pragma once
// ============================================================================
// ВАРИАНТ: Калькулятор себестоимости продукции.
//
// Header-only модуль для встраивания в REST-сервер rest-c.
// Реализует прямую задачу: по затратам, количеству единиц и цене реализации
// считает полную себестоимость, себестоимость единицы и маржинальность.
//
// ВАЖНО: имя namespace должно остаться TaskVariant — так работает task.hpp.
// ============================================================================

#include <string>
#include <cmath>
#include <cstdlib>
#include <cctype>
#include "../../json.hpp"

namespace TaskVariant {

    // ------------------------------------------------------------------------
    // Структура входных данных. Соответствует полям JSON-запроса.
    // ------------------------------------------------------------------------
    struct Input {
        double material_cost;   // материальные затраты,     0 .. 1e12
        double labor_cost;      // оплата труда,              0 .. 1e12
        double depreciation;    // амортизация,               0 .. 1e12
        double other_cost;      // прочие затраты,            0 .. 1e12
        int    units;           // количество единиц,         1 .. 1e9
        double unit_price;      // цена реализации,           0 .. 1e12
        std::string parse_error; // ошибка разбора JSON (пустая, если всё ок)
    };

    // ------------------------------------------------------------------------
    // Структура выходных данных. Соответствует полям JSON-ответа.
    // ------------------------------------------------------------------------
    struct Output {
        double total_cost;      // полная себестоимость
        double unit_cost;       // себестоимость единицы
        double revenue;         // выручка
        double profit;          // прибыль
        double margin;          // маржинальность, %
    };

    // ------------------------------------------------------------------------
    // Константы (совпадают с константами консольного проекта).
    // ------------------------------------------------------------------------
    inline constexpr double    MAX_COST = 1e12;
    inline constexpr long long MAX_UNITS = 1000000000LL;
    inline constexpr long long MIN_UNITS = 1;
    inline constexpr double    EPS = 1e-9;

    // ------------------------------------------------------------------------
    // Вспомогательная функция: проверить, что после числа в строке
    // идут только пробелы. Используется при разборе JSON.
    // ------------------------------------------------------------------------
    inline bool only_spaces_left(const std::string& s, std::size_t pos)
    {
        while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos])))
            ++pos;
        return pos == s.size();
    }

    // ------------------------------------------------------------------------
    // Разбор JSON-тела запроса в Input.
    //
    // Отличия от шаблона variant_roi.hpp:
    //   - отсутствующее поле даёт parse_error, а не молчаливый 0.0
    //     (важно: unit_price может быть 0 по условию задачи, и шаблон
    //      не отличил бы «цена 0» от «поле забыли передать»);
    //   - проверяется, что после числа нет мусора.
    // ------------------------------------------------------------------------
    inline Input parse(const std::string& body)
    {
        Input in{};
        in.parse_error = "";

        // Проверка, что тело — JSON-объект
        std::size_t first = body.find_first_not_of(" \t\r\n");
        std::size_t last = body.find_last_not_of(" \t\r\n");
        if (first == std::string::npos || body[first] != '{' || body[last] != '}')
        {
            in.parse_error = "request body must be a JSON object";
            return in;
        }

        auto get_d = [&](const std::string& key, double& out) -> bool {
            std::string needle = "\"" + key + "\"";
            auto p = body.find(needle);
            if (p == std::string::npos)
            {
                in.parse_error = "missing field: " + key;
                return false;
            }
            p = body.find(':', p + needle.size());
            if (p == std::string::npos)
            {
                in.parse_error = "missing field: " + key;
                return false;
            }
            // Пропускаем пробелы после двоеточия
            std::size_t v = p + 1;
            while (v < body.size() && std::isspace(static_cast<unsigned char>(body[v])))
                ++v;
            if (v >= body.size() || (!std::isdigit(static_cast<unsigned char>(body[v]))
                && body[v] != '-' && body[v] != '+' && body[v] != '.'))
            {
                in.parse_error = key + " must be a number";
                return false;
            }
            // strtod читает число и возвращает указатель на первый непрочитанный символ
            char* end = nullptr;
            double val = std::strtod(body.c_str() + v, &end);
            if (end == body.c_str() + v || !std::isfinite(val))
            {
                in.parse_error = key + " must be a finite number";
                return false;
            }
            // После числа допускаются только пробелы, ',' или '}'
            std::size_t after = static_cast<std::size_t>(end - body.c_str());
            while (after < body.size()
                && std::isspace(static_cast<unsigned char>(body[after])))
                ++after;
            if (after < body.size() && body[after] != ',' && body[after] != '}')
            {
                in.parse_error = key + " must be a number";
                return false;
            }
            out = val;
            return true;
            };

        if (!get_d("material_cost", in.material_cost)) return in;
        if (!get_d("labor_cost", in.labor_cost))    return in;
        if (!get_d("depreciation", in.depreciation))  return in;
        if (!get_d("other_cost", in.other_cost))    return in;

        double units_d = 0.0;
        if (!get_d("units", units_d)) return in;
        if (units_d != std::floor(units_d))
        {
            in.parse_error = "units must be an integer";
            return in;
        }
        in.units = static_cast<int>(units_d);

        if (!get_d("unit_price", in.unit_price)) return in;

        return in;
    }

    // ------------------------------------------------------------------------
    // Проверка входных данных.
    // Возвращает "" если всё ок, иначе — текст ошибки.
    // ------------------------------------------------------------------------
    inline std::string validate(const Input& in)
    {
        // Сначала — ошибка разбора (если была)
        if (!in.parse_error.empty())
            return in.parse_error;

        if (in.material_cost < 0.0 || in.material_cost > MAX_COST)
            return "material_cost must be in [0, 1e12]";
        if (in.labor_cost < 0.0 || in.labor_cost > MAX_COST)
            return "labor_cost must be in [0, 1e12]";
        if (in.depreciation < 0.0 || in.depreciation > MAX_COST)
            return "depreciation must be in [0, 1e12]";
        if (in.other_cost < 0.0 || in.other_cost > MAX_COST)
            return "other_cost must be in [0, 1e12]";

        // !(T >= MIN && T <= MAX) дополнительно отклоняет NaN
        if (!(in.units >= MIN_UNITS && in.units <= MAX_UNITS))
            return "units must be in [1, 1e9]";

        if (in.unit_price < 0.0 || in.unit_price > MAX_COST)
            return "unit_price must be in [0, 1e12]";

        return "";
    }

    // ------------------------------------------------------------------------
    // Основные расчёты. Формулы перенесены из Calc.cpp / Solve.cpp
    // консольного проекта.
    // ------------------------------------------------------------------------
    inline Output calculate(const Input& in)
    {
        Output out{};

        // Полная себестоимость: сумма четырёх статей затрат
        out.total_cost = in.material_cost + in.labor_cost
            + in.depreciation + in.other_cost;

        // Себестоимость единицы (units >= 1 гарантировано validate)
        out.unit_cost = out.total_cost / static_cast<double>(in.units);

        // Выручка = цена × количество
        out.revenue = in.unit_price * static_cast<double>(in.units);

        // Прибыль = выручка − себестоимость
        out.profit = out.revenue - out.total_cost;

        // Маржинальность через выручку (зафиксировано в постановке задачи)
        // При revenue = 0 маржинальность не определена — вернём 0.
        if (out.revenue > EPS)
            out.margin = (out.profit / out.revenue) * 100.0;
        else
            out.margin = 0.0;

        return out;
    }

    // ------------------------------------------------------------------------
    // Формирование JSON-ответа из Output.
    // Числа округляются до 2 знаков после запятой (копейки / проценты).
    // ------------------------------------------------------------------------
    inline std::string to_json(const Output& out)
    {
        JObj o;
        o.num("total_cost", out.total_cost);
        o.num("unit_cost", out.unit_cost);
        o.num("revenue", out.revenue);
        o.num("profit", out.profit);
        o.num("margin", out.margin);
        return o.str();
    }

} // namespace TaskVariant