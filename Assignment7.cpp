// ============================================================================
// Program Name: EECS 348 Assignment 7
// Description:  Object-oriented C++ program that connects to the EECS MySQL
//               server, creates the five tables Student7, Faculty7,
//               Enrollment7, Offering7 and Course7, loads their data, runs 12
//               SQL queries in order, and prints each query's number,
//               description and results as a formatted text table.
// Inputs:       No input files or keyboard input. All data is built into the
//               program (copied from the five .SQL files in
//               Assignment7SQLTables.zip).
// Output:       For each of the 12 queries: "N. <description>" followed by an
//               ASCII table of results. Queries 10 and 12 first modify the
//               Student7 table, then print the whole table.
// Collaborators: None.
// Other sources: Gemini (base program: class structure, table printer, queries),
//               ChatGPT (used only for the required two-GenAI comparison, no
//               code from it appears here), and Claude (helped me plan and
//               write the three improvements described below and the comments).
// Author:       Josselyn T. Bui
// Creation date: December 1, 2026
//
// Improvements made to the Gemini base program:
//   1. One multi-row INSERT per table instead of 75 single-row INSERTs.
//   2. One Statement object created once and reused for every call.
//   3. ORDER BY added to Query 8; executeUpdate renamed executeStatement.
//
// Compile: g++ Assignment7.cpp -o Assignment7 -lmysqlcppconn
//
// Credentials note: The DB_USER, DB_PASS and DB_NAME constants below hold
//               placeholders in this submitted copy. I filled in my real EECS
//               MySQL username, password and database name only to compile and
//               test the program on the cycle server, then restored the
//               placeholders before pushing to GitHub so my login information
//               is never stored in the repository.
// ============================================================================

#include <iostream>   // std::cout and std::cerr for printing
#include <iomanip>    // std::setw and std::left for column alignment
#include <string>     // std::string for SQL text and values
#include <vector>     // std::vector for rows, widths and value lists
#include <memory>     // std::unique_ptr for automatic cleanup

// Required MySQL Connector/C++ headers
#include <mysql_driver.h>        // driver that creates connections
#include <mysql_connection.h>    // sql::Connection
#include <cppconn/statement.h>   // sql::Statement
#include <cppconn/resultset.h>   // sql::ResultSet and its metadata
#include <cppconn/exception.h>   // sql::SQLException

// Connection settings. Replace the three placeholders with the real values.
const std::string DB_HOST = "tcp://mysql.eecs.ku.edu:3306"; // EECS MySQL server
const std::string DB_USER = "YOUR_USERNAME";                // 348f26_ + logon id
const std::string DB_PASS = "YOUR_PASSWORD";                // password from Canvas
const std::string DB_NAME = "YOUR_DATABASE_NAME";           // 348f26_ + logon id

// ----------------------------------------------------------------------------
// Class: ResultPrinter
// Source: Gemini wrote this class; I only commented it in my own words.
// Purpose: Prints any ResultSet as an ASCII table whose column widths fit the
//          data, so wide tables like Student7 stay lined up.
// ----------------------------------------------------------------------------
class ResultPrinter {
public:
    // Reads the whole result set, measures column widths, then prints it.
    static void printTable(sql::ResultSet* res) {
        if (!res) return;                                   // nothing to print

        sql::ResultSetMetaData* meta = res->getMetaData();  // column info
        int colCount = meta->getColumnCount();              // number of columns

        std::vector<std::string> headers(colCount);         // column names
        std::vector<size_t> colWidths(colCount, 0);         // widest text per column

        for (int i = 0; i < colCount; ++i) {                // MySQL columns start at 1
            headers[i] = meta->getColumnLabel(i + 1);       // use the label (AS name)
            colWidths[i] = headers[i].length();             // header sets min width
        }

        std::vector<std::vector<std::string>> rows;         // every row as text
        while (res->next()) {                               // go row by row
            std::vector<std::string> row(colCount);         // one row's cells
            for (int i = 0; i < colCount; ++i) {            // go cell by cell
                if (res->isNull(i + 1)) {                   // SQL NULL value
                    row[i] = "NULL";                        // show it as text
                } else {
                    row[i] = res->getString(i + 1);         // read value as text
                }
                if (row[i].length() > colWidths[i]) {       // wider than before?
                    colWidths[i] = row[i].length();         // widen the column
                }
            }
            rows.push_back(row);                            // keep the finished row
        }

        // Small helper that prints a line like +-----+-------+
        auto printBorder = [&]() {
            std::cout << "+";                               // left edge
            for (int i = 0; i < colCount; ++i) {
                std::cout << std::string(colWidths[i] + 2, '-') << "+"; // one segment
            }
            std::cout << "\n";                              // end of the line
        };

        printBorder();                                      // top border
        std::cout << "|";                                   // start header line
        for (int i = 0; i < colCount; ++i) {
            std::cout << " " << std::left                   // left-align names
                      << std::setw(static_cast<int>(colWidths[i]))
                      << headers[i] << " |";                // padded name + divider
        }
        std::cout << "\n";                                  // end header line
        printBorder();                                      // border under header

        if (rows.empty()) {                                 // query returned nothing
            std::cout << "| (0 rows returned)\n";           // say so explicitly
        } else {
            for (const auto& row : rows) {                  // print each data row
                std::cout << "|";                           // start of the row
                for (int i = 0; i < colCount; ++i) {
                    std::cout << " " << std::left
                              << std::setw(static_cast<int>(colWidths[i]))
                              << row[i] << " |";            // padded cell + divider
                }
                std::cout << "\n";                          // end of the row
            }
        }
        printBorder();                                      // bottom border
        std::cout << "\n";                                  // blank line between queries
    }
};

// ----------------------------------------------------------------------------
// Class: DatabaseManager
// Source: Gemini wrote the original; improvement 2 (reused Statement) and the
//         executeStatement rename (improvement 3) were added with Claude.
// Purpose: Owns the connection and one Statement, runs SQL that returns no
//          results (DROP, CREATE, INSERT, UPDATE), and runs SELECTs and prints
//          them.
// ----------------------------------------------------------------------------
class DatabaseManager {
private:
    sql::mysql::MySQL_Driver* driver;           // driver singleton (not owned)
    std::unique_ptr<sql::Connection> conn;      // connection, freed automatically
    std::unique_ptr<sql::Statement> stmt;       // ONE statement reused for all SQL
    // Note: stmt is declared after conn so it is destroyed first, which is
    // the safe order.

public:
    // Connects to MySQL, picks the database, and creates the shared Statement.
    DatabaseManager(const std::string& host, const std::string& user,
                    const std::string& pass, const std::string& db) {
        driver = sql::mysql::get_mysql_driver_instance();   // get the driver
        conn.reset(driver->connect(host, user, pass));      // open the connection
        conn->setSchema(db);                                // use my database
        stmt.reset(conn->createStatement());                // improvement 2: create once
    }

    // Runs any statement that does not need a result table printed.
    // Renamed from executeUpdate because it calls execute(), which accepts any
    // statement type (improvement 3).
    void executeStatement(const std::string& sqlText) {
        stmt->execute(sqlText);                             // reuse the shared Statement
    }

    // Prints "N. description", runs a SELECT, and prints the result table.
    void executeAndPrintQuery(int queryNum, const std::string& description,
                              const std::string& sqlText) {
        std::cout << queryNum << ". " << description << "\n";  // required header line
        std::unique_ptr<sql::ResultSet> res(stmt->executeQuery(sqlText)); // run SELECT
        ResultPrinter::printTable(res.get());               // format and print it
    }   // res is freed here, before the next call reuses stmt
};

// ----------------------------------------------------------------------------
// Class: UniversityDatabaseApp
// Source: Gemini wrote the structure and queries. Improvement 1 (insertRows and
//         the value-tuple lists) and the Query 8 ORDER BY were added with Claude.
// Purpose: Builds the schema, loads the data, and runs all 12 queries.
// ----------------------------------------------------------------------------
class UniversityDatabaseApp {
private:
    DatabaseManager db;                         // all database work goes through this

    // Improvement 1: builds ONE multi-row INSERT from a list of value tuples
    // and runs it, so each table needs one round trip instead of one per row.
    void insertRows(const std::string& table, const std::string& columns,
                    const std::vector<std::string>& tuples) {
        std::string sqlText = "INSERT INTO " + table + " (" + columns + ") VALUES ";
        for (size_t i = 0; i < tuples.size(); ++i) {        // add every row
            if (i > 0) sqlText += ", ";                     // comma BETWEEN rows only
            sqlText += tuples[i];                           // add this row's values
        }
        db.executeStatement(sqlText);                       // send one statement
    }

    // Drops old copies of the tables and recreates all five (names end in 7).
    // Source: Gemini.
    void setupTables() {
        const std::vector<std::string> ddlStatements = {
            "DROP TABLE IF EXISTS Student7",                // remove old Student7
            "CREATE TABLE Student7 (StdNo CHAR(11), StdFirstName VARCHAR(50), "
            "StdLastName VARCHAR(50), StdCity VARCHAR(50), StdState CHAR(2), "
            "StdZip CHAR(10), StdMajor CHAR(6), StdClass CHAR(6), "
            "StdGPA DECIMAL(3,2) DEFAULT 0, PRIMARY KEY (StdNo))",

            "DROP TABLE IF EXISTS Faculty7",                // remove old Faculty7
            "CREATE TABLE Faculty7 (FacNo CHAR(11), FacFirstName VARCHAR(30), "
            "FacLastName VARCHAR(30), FacCity VARCHAR(30), FacState CHAR(2), "
            "FacDept CHAR(10), FacRank CHAR(4), FacSalary DECIMAL(10,2), "
            "FacSupervisor CHAR(11), FacHireDate DATE, FacZipCode CHAR(10), "
            "PRIMARY KEY (FacNo))",

            "DROP TABLE IF EXISTS Enrollment7",             // remove old Enrollment7
            "CREATE TABLE Enrollment7 (OfferNo INTEGER, StdNo CHAR(11), "
            "EnrGrade DECIMAL(3,2), PRIMARY KEY (OfferNo, StdNo))",

            "DROP TABLE IF EXISTS Offering7",               // remove old Offering7
            "CREATE TABLE Offering7 (OfferNo INTEGER, CourseNo CHAR(6), "
            "OffTerm CHAR(6), OffYear INTEGER, OffLocation VARCHAR(30), "
            "OffTime VARCHAR(10), FacNo CHAR(11), OffDays CHAR(6) DEFAULT 'MW', "
            "PRIMARY KEY (OfferNo))",

            "DROP TABLE IF EXISTS Course7",                 // remove old Course7
            "CREATE TABLE Course7 (CourseNo CHAR(6), CrsDesc VARCHAR(50), "
            "CrsUnits INTEGER, PRIMARY KEY (CourseNo))"
        };

        for (const auto& s : ddlStatements) {               // run them in order
            db.executeStatement(s);                         // one statement each
        }
    }

    // Loads all rows from the five .SQL files, one multi-row INSERT per table.
    // Source: data copied from the assignment's .SQL files (via Gemini);
    //         batching approach added with Claude.
    void populateData() {
        // Student7: column list is written once, then 11 rows of values.
        insertRows("Student7",
            "StdNo, StdFirstName, StdLastName, StdCity, StdState, StdMajor, StdClass, StdGPA, StdZip",
            {
            "('123-45-6789','HOMER','WELLS','SEATTLE','WA','IS','FR',3.00,'98121-1111')",
            "('124-56-7890','BOB','NORBERT','BOTHELL','WA','FIN','JR',2.70,'98011-2121')",
            "('234-56-7890','CANDY','KENDALL','TACOMA','WA','ACCT','JR',3.50,'99042-3321')",
            "('345-67-8901','WALLY','KENDALL','SEATTLE','WA','IS','SR',2.80,'98123-1141')",
            "('456-78-9012','JOE','ESTRADA','SEATTLE','WA','FIN','SR',3.20,'98121-2333')",
            "('567-89-0123','MARIAH','DODGE','SEATTLE','WA','IS','JR',3.60,'98114-0021')",
            "('678-90-1234','TESS','DODGE','REDMOND','WA','ACCT','SO',3.30,'98116-2344')",
            "('789-01-2345','ROBERTO','MORALES','SEATTLE','WA','FIN','JR',2.50,'98121-2212')",
            "('876-54-3210','CRISTOPHER','COLAN','SEATTLE','WA','IS','SR',4.00,'98114-1332')",
            "('890-12-3456','LUKE','BRAZZI','SEATTLE','WA','IS','SR',2.20,'98116-0021')",
            "('901-23-4567','WILLIAM','PILGRIM','BOTHELL','WA','IS','SO',3.80,'98113-1885')"
            });

        // Faculty7: 6 rows. FacSupervisor is NULL for the two top professors.
        insertRows("Faculty7",
            "FacNo, FacFirstName, FacLastName, FacCity, FacState, FacDept, FacRank, FacSalary, FacSupervisor, FacHireDate, FacZipCode",
            {
            "('543-21-0987','VICTORIA','EMMANUEL','BOTHELL','WA','MS','PROF',120000.00,NULL,'2008-04-15','98011-2242')",
            "('765-43-2109','NICKI','MACON','BELLEVUE','WA','FIN','PROF',65000.00,NULL,'2009-04-11','98015-9945')",
            "('654-32-1098','LEONARD','FIBON','SEATTLE','WA','MS','ASSC',70000.00,'543-21-0987','2006-05-01','98121-0094')",
            "('098-76-5432','LEONARD','VINCE','SEATTLE','WA','MS','ASST',35000.00,'654-32-1098','2007-04-10','98111-9921')",
            "('876-54-3210','CRISTOPHER','COLAN','SEATTLE','WA','MS','ASST',40000.00,'654-32-1098','2011-03-01','98114-1332')",
            "('987-65-4321','JULIA','MILLS','SEATTLE','WA','FIN','ASSC',75000.00,'765-43-2109','2012-03-15','98114-9954')"
            });

        // Course7: 7 rows.
        insertRows("Course7", "CourseNo, CrsDesc, CrsUnits", {
            "('FIN300','FUNDAMENTALS OF FINANCE',4)",
            "('FIN450','PRINCIPLES OF INVESTMENTS',4)",
            "('FIN480','CORPORATE FINANCE',4)",
            "('IS320','FUNDAMENTALS OF BUSINESS PROGRAMMING',4)",
            "('IS460','SYSTEMS ANALYSIS',4)",
            "('IS470','BUSINESS DATA COMMUNICATIONS',4)",
            "('IS480','FUNDAMENTALS OF DATABASE MANAGEMENT',4)"
            });

        // Offering7: 13 rows. FacNo is NULL for offerings 1111 and 2222.
        insertRows("Offering7",
            "OfferNo, CourseNo, OffTerm, OffYear, OffLocation, OffTime, FacNo, OffDays",
            {
            "(1111,'IS320','SUMMER',2020,'BLM302','10:30:00',NULL,'MW')",
            "(1234,'IS320','FALL',2019,'BLM302','10:30:00','098-76-5432','MW')",
            "(2222,'IS460','SUMMER',2019,'BLM412','13:30:00',NULL,'TTH')",
            "(3333,'IS320','SPRING',2020,'BLM214','08:30:00','098-76-5432','MW')",
            "(4321,'IS320','FALL',2019,'BLM214','15:30:00','098-76-5432','TTH')",
            "(4444,'IS320','WINTER',2020,'BLM302','15:30:00','543-21-0987','TTH')",
            "(5555,'FIN300','WINTER',2020,'BLM207','08:30:00','765-43-2109','MW')",
            "(5678,'IS480','WINTER',2020,'BLM302','10:30:00','987-65-4321','MW')",
            "(5679,'IS480','SPRING',2020,'BLM412','15:30:00','876-54-3210','TTH')",
            "(6666,'FIN450','WINTER',2020,'BLM212','10:30:00','987-65-4321','TTH')",
            "(7777,'FIN480','SPRING',2020,'BLM305','13:30:00','765-43-2109','MW')",
            "(8888,'IS320','SUMMER',2020,'BLM405','13:30:00','654-32-1098','MW')",
            "(9876,'IS460','SPRING',2020,'BLM307','13:30:00','654-32-1098','TTH')"
            });

        // Enrollment7: 38 rows of (offering number, student number, grade).
        insertRows("Enrollment7", "OfferNo, StdNo, EnrGrade", {
            "(1234,'123-45-6789',3.30)", "(1234,'234-56-7890',3.50)",
            "(1234,'345-67-8901',3.20)", "(1234,'456-78-9012',3.10)",
            "(1234,'567-89-0123',3.80)", "(1234,'678-90-1234',3.40)",
            "(4321,'123-45-6789',3.50)", "(4321,'124-56-7890',3.20)",
            "(4321,'789-01-2345',3.50)", "(4321,'876-54-3210',3.10)",
            "(4321,'890-12-3456',3.40)", "(4321,'901-23-4567',3.10)",
            "(5555,'123-45-6789',3.20)", "(5555,'124-56-7890',2.70)",
            "(5678,'123-45-6789',3.20)", "(5678,'234-56-7890',2.80)",
            "(5678,'345-67-8901',3.30)", "(5678,'456-78-9012',3.40)",
            "(5678,'567-89-0123',2.60)", "(5679,'123-45-6789',2.00)",
            "(5679,'124-56-7890',3.70)", "(5679,'678-90-1234',3.30)",
            "(5679,'789-01-2345',3.80)", "(5679,'890-12-3456',2.90)",
            "(5679,'901-23-4567',3.10)", "(6666,'234-56-7890',3.10)",
            "(6666,'567-89-0123',3.60)", "(7777,'876-54-3210',3.40)",
            "(7777,'890-12-3456',3.70)", "(7777,'901-23-4567',3.40)",
            "(9876,'124-56-7890',3.50)", "(9876,'234-56-7890',3.20)",
            "(9876,'345-67-8901',3.20)", "(9876,'456-78-9012',3.40)",
            "(9876,'567-89-0123',2.60)", "(9876,'678-90-1234',3.30)",
            "(9876,'901-23-4567',4.00)", "(1111,'901-23-4567',0.00)"
            });
    }

    // Runs the 12 required queries in the required order.
    // Source: Gemini wrote the queries; Query 8 ORDER BY added with Claude.
    // Order matters: Query 11 must run after Query 10 so it finds ALICE SMITH.
    void runQueries() {
        // Query 1: every student whose major is IS.
        db.executeAndPrintQuery(1,
            "Retrieve all student information for those whose major is 'IS'.",
            "SELECT * FROM Student7 WHERE StdMajor = 'IS'");

        // Query 2: students with more than two enrollment rows.
        db.executeAndPrintQuery(2,
            "Retrieve the student numbers (StdNo) of students enrolled in more than two courses.",
            "SELECT StdNo FROM Enrollment7 GROUP BY StdNo HAVING COUNT(*) > 2");

        // Query 3: 2025 minus 15 years is 2010, so hired in 2010 or earlier.
        // Faculty7 holds all faculty, so no rank filter is applied.
        db.executeAndPrintQuery(3,
            "List first and last names of professors employed for more than 15 years as of 2025 (hired in 2010 or earlier).",
            "SELECT FacFirstName, FacLastName FROM Faculty7 WHERE YEAR(FacHireDate) <= 2010");

        // Query 4: offerings in Summer 2020.
        db.executeAndPrintQuery(4,
            "Retrieve all course numbers from the Offering table offered in Summer 2020.",
            "SELECT CourseNo FROM Offering7 WHERE OffTerm = 'SUMMER' AND OffYear = 2020");

        // Query 5: zip codes are stored as 98114-xxxx, so match the prefix.
        db.executeAndPrintQuery(5,
            "List first and last names of professors who live in Zip code 98114.",
            "SELECT FacFirstName, FacLastName FROM Faculty7 WHERE FacZipCode LIKE '98114%'");

        // Query 6: highest GPA below the maximum is the second-highest GPA.
        db.executeAndPrintQuery(6,
            "Retrieve the second-highest GPA from the Student table.",
            "SELECT MAX(StdGPA) AS SecondHighestGPA FROM Student7 "
            "WHERE StdGPA < (SELECT MAX(StdGPA) FROM Student7)");

        // Query 7: people whose first and last name appear in both tables.
        db.executeAndPrintQuery(7,
            "Retrieve first and last names of individuals who appear in both Student and Faculty tables.",
            "SELECT DISTINCT s.StdFirstName AS FirstName, s.StdLastName AS LastName "
            "FROM Student7 s INNER JOIN Faculty7 f "
            "ON s.StdFirstName = f.FacFirstName AND s.StdLastName = f.FacLastName");

        // Query 8: courses per student. Improvement 3: ORDER BY gives a fixed order.
        db.executeAndPrintQuery(8,
            "Retrieve student number, first and last names, and the number of selected courses.",
            "SELECT s.StdNo, s.StdFirstName, s.StdLastName, COUNT(e.OfferNo) AS SelectedCourses "
            "FROM Student7 s LEFT JOIN Enrollment7 e ON s.StdNo = e.StdNo "
            "GROUP BY s.StdNo, s.StdFirstName, s.StdLastName "
            "ORDER BY s.StdNo");

        // Query 9: three highest salaries across all faculty.
        db.executeAndPrintQuery(9,
            "Retrieve first and last names and salaries for the top three highest-paid professors.",
            "SELECT FacFirstName, FacLastName, FacSalary FROM Faculty7 "
            "ORDER BY FacSalary DESC LIMIT 3");

        // Query 10: insert ALICE SMITH, then show the whole Student7 table.
        db.executeStatement(
            "INSERT INTO Student7 (StdNo, StdFirstName, StdLastName, StdCity, StdState, StdMajor, StdClass, StdGPA, StdZip) "
            "VALUES ('888-88-8888', 'ALICE', 'SMITH', 'TOPEKA', 'KS', 'CS', 'JR', 3.85, '66610-1234')");
        db.executeAndPrintQuery(10,
            "Insert junior CS student ALICE SMITH and display updated Student7 table.",
            "SELECT * FROM Student7");

        // Query 11: students with no enrollment rows (ALICE, since Query 10 ran).
        db.executeAndPrintQuery(11,
            "Retrieve all student information for students with no enrollment records.",
            "SELECT s.* FROM Student7 s LEFT JOIN Enrollment7 e ON s.StdNo = e.StdNo "
            "WHERE e.StdNo IS NULL");

        // Query 12: move BOB NORBERT to Overland Park, KS, then show the table.
        // The assignment gives no zip code, so 66204-0000 is my assumption.
        db.executeStatement(
            "UPDATE Student7 SET StdCity = 'OVERLAND PARK', StdState = 'KS', StdZip = '66204-0000' "
            "WHERE StdFirstName = 'BOB' AND StdLastName = 'NORBERT'");
        db.executeAndPrintQuery(12,
            "Update BOB NORBERT to Overland Park, KS and display updated Student7 table.",
            "SELECT * FROM Student7");
    }

public:
    // Connects to the database by constructing the DatabaseManager member.
    UniversityDatabaseApp(const std::string& host, const std::string& user,
                          const std::string& pass, const std::string& database)
        : db(host, user, pass, database) {}

    // Runs the whole assignment: schema, data, then the 12 queries.
    void run() {
        setupTables();     // create the five tables
        populateData();    // load the rows
        runQueries();      // run and print all queries
    }
};

// Program entry point. Source: Gemini.
int main() {
    try {
        UniversityDatabaseApp app(DB_HOST, DB_USER, DB_PASS, DB_NAME); // connect
        app.run();                                                     // do the work
    } catch (const sql::SQLException& e) {                // any MySQL error
        std::cerr << "MySQL Error: " << e.what()
                  << " (Error Code: " << e.getErrorCode()
                  << ", SQLState: " << e.getSQLState() << ")\n";
        return 1;                                         // signal failure
    } catch (const std::exception& e) {                   // any other error
        std::cerr << "Standard Error: " << e.what() << "\n";
        return 1;                                         // signal failure
    }
    return 0;                                             // success
}