// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cctype>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace InstanceToolsDatabase
{
struct ModuleSettings
{
    std::string Database = "customs";
    std::filesystem::path SqlDirectory;
    bool AutomaticUpdates = true;
};

inline ModuleSettings Settings;

inline bool IsValidIdentifier(std::string_view value)
{
    if (value.empty() || value.size() > 64)
        return false;

    for (unsigned char character : value)
        if (!((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
            || (character >= '0' && character <= '9') || character == '_'))
            return false;

    return true;
}

inline std::string QuoteIdentifier(std::string_view value)
{
    if (!IsValidIdentifier(value))
        throw std::invalid_argument("Custom database name must contain 1-64 ASCII letters, digits or underscores");

    return "`" + std::string(value) + "`";
}

namespace Detail
{
enum class TokenKind
{
    Word,
    Quoted,
    Comment,
    Symbol
};
struct Token
{
    TokenKind Kind;
    std::string_view Text;
};

inline bool IsWord(unsigned char character)
{
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
        || (character >= '0' && character <= '9') || character == '_' || character == '$';
}

inline std::vector<Token> Tokenize(std::string_view sql)
{
    std::vector<Token> tokens;
    for (std::size_t position = 0; position < sql.size();)
    {
        std::size_t start = position;
        char character = sql[position];
        if (character == '\'' || character == '"' || character == '`')
        {
            char quote = character;
            bool closed = false;
            ++position;
            while (position < sql.size())
            {
                if (sql[position] == '\\' && position + 1 < sql.size())
                    position += 2;
                else if (sql[position] == quote)
                {
                    ++position;
                    if (position < sql.size() && sql[position] == quote)
                        ++position;
                    else
                    {
                        closed = true;
                        break;
                    }
                }
                else
                    ++position;
            }
            if (!closed)
                throw std::invalid_argument("Unterminated SQL quote");

            tokens.push_back({TokenKind::Quoted, sql.substr(start, position - start)});
        }
        else if (character == '#' || (sql.substr(position, 2) == "--" &&
            (position + 2 == sql.size() || std::isspace(static_cast<unsigned char>(sql[position + 2])))))
        {
            position = sql.find('\n', position);
            if (position == std::string_view::npos)
                position = sql.size();

            tokens.push_back({TokenKind::Comment, sql.substr(start, position - start)});
        }
        else if (sql.substr(position, 2) == "/*")
        {
            auto end = sql.find("*/", position + 2);
            if (end == std::string_view::npos)
                throw std::invalid_argument("Unterminated SQL comment");

            position = end + 2;
            tokens.push_back({TokenKind::Comment, sql.substr(start, position - start)});
        }
        else if (IsWord(static_cast<unsigned char>(character)))
        {
            while (position < sql.size() && IsWord(static_cast<unsigned char>(sql[position])))
                ++position;

            tokens.push_back({TokenKind::Word, sql.substr(start, position - start)});
        }
        else
        {
            ++position;
            tokens.push_back({TokenKind::Symbol, sql.substr(start, 1)});
        }
    }
    return tokens;
}

inline bool IsWhitespace(Token const& token)
{
    return token.Kind == TokenKind::Symbol && std::isspace(static_cast<unsigned char>(token.Text.front()));
}
}

inline std::string RenderSql(std::string_view sql, std::string_view database)
{
    auto quoted = QuoteIdentifier(database);
    auto tokens = Detail::Tokenize(sql);
    std::string output;
    for (std::size_t index = 0; index < tokens.size(); ++index)
    {
        auto const& token = tokens[index];
        bool schema = (token.Kind == Detail::TokenKind::Word && token.Text == "customs")
            || (token.Kind == Detail::TokenKind::Quoted && token.Text == "`customs`");
        auto next = index + 1;
        while (next < tokens.size() && (Detail::IsWhitespace(tokens[next])
            || tokens[next].Kind == Detail::TokenKind::Comment))
            ++next;

        if (schema && next < tokens.size() && tokens[next].Text == ".")
            output += quoted;
        else
            output += token.Text;
    }
    return output;
}

inline std::string Sql(std::string_view sql)
{
    return RenderSql(sql, Settings.Database);
}

inline std::vector<std::string> SplitStatements(std::string_view sql)
{
    auto tokens = Detail::Tokenize(sql);
    std::vector<std::string> statements;
    std::string current;
    auto append = [&]
    {
        auto begin = current.find_first_not_of(" \t\r\n");
        if (begin != std::string::npos)
        {
            auto end = current.find_last_not_of(" \t\r\n");
            auto statement = current.substr(begin, end - begin + 1);
            std::string upper = statement.substr(0, statement.find_first_of(" \t\r\n"));
            for (char& character : upper)
                character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));

            if (upper == "USE" || upper == "DELIMITER")
                throw std::invalid_argument("USE and DELIMITER require the external SQL migrator");

            statements.push_back(std::move(statement));
        }
        current.clear();
    };
    for (auto const& token : tokens)
    {
        if (token.Kind == Detail::TokenKind::Symbol && token.Text == ";")
            append();
        else if (token.Kind == Detail::TokenKind::Comment && !token.Text.starts_with("/*!"))
            current += ' ';
        else
            current += token.Text;
    }
    append();
    return statements;
}

// Validate the whole script before executing it, and record success only after every statement succeeded.
template <typename Execute, typename MarkApplied>
void ApplyMigration(std::string_view sql, std::string_view database, Execute&& execute, MarkApplied&& markApplied)
{
    auto statements = SplitStatements(RenderSql(sql, database));
    if (statements.empty())
        throw std::invalid_argument("Empty custom module migration");

    for (auto const& statement : statements)
        if (!execute(statement))
            throw std::runtime_error("Custom module SQL migration failed");

    markApplied();
}
}
