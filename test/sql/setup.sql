CREATE EXTENSION tessera;

-- types of the examples, all of them unknown to PostgreSQL itself
CREATE TYPE mood AS ENUM ('sad', 'ok', 'happy');
CREATE TYPE address AS (street text, zip int);
CREATE DOMAIN positive AS int CHECK (VALUE > 0);
CREATE DOMAIN required AS text NOT NULL;
CREATE TYPE "Odd: type" AS (a int);

CREATE TABLE person (id int, name text, home address, born date);
INSERT INTO person VALUES
    (1, 'Marcus', ROW('Via Appia', 1), '0121-04-26'),
    (2, 'Livia', NULL, NULL);
