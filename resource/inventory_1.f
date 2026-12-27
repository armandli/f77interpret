C     AN INVENTORY: records in a direct access file, found through a
C     hash of their names. Commands are read from a text, a report is
C     printed, what goes wrong is counted.
      PROGRAM INVENT
      INTEGER SLOTS, NCMDS
      PARAMETER (SLOTS = 11, NCMDS = 9)
      CHARACTER*30 CMDS(NCMDS)
      CHARACTER VERB*6, ITEM*8, NAME*8
      INTEGER I, QTY, STOCK, SLOT, ERRORS
      REAL PRICE, COST, TOTAL
      LOGICAL FOUND
      DATA ERRORS /0/, TOTAL /0.0/
      DATA CMDS /'ADD    BOLT     100  0.25',
     &           'ADD    NUT      250  0.10',
     &           'ADD    WRENCH     5 12.50', 'REMOVE BOLT      30',
     &           'REMOVE NUT      300', 'ADD    BOLT      10  0.30',
     &           'REMOVE HAMMER     1', 'PAINT  NUT        1',
     &           'ADD    GEAR    1X00  1.00'/
      OPEN (20, STATUS = 'SCRATCH', ACCESS = 'DIRECT', RECL = 32,
     &      FORM = 'UNFORMATTED')
      DO 10 I = 1, SLOTS
10      WRITE (20, REC = I) '        ', 0, 0.0
      DO 80 I = 1, NCMDS
        READ (CMDS(I), 20, ERR = 60) VERB, ITEM, QTY, PRICE
20      FORMAT (A6, 1X, A8, BN, I5, F6.0)
        CALL LOOKUP(20, SLOTS, ITEM, SLOT, FOUND)
        IF (SLOT .EQ. 0) STOP 'THE TABLE IS FULL'
        READ (20, REC = SLOT) NAME, STOCK, COST
        IF (VERB .EQ. 'ADD') THEN
          STOCK = STOCK + QTY
          WRITE (20, REC = SLOT) ITEM, STOCK, PRICE
        ELSE IF (VERB .NE. 'REMOVE') THEN
          PRINT 70, I, 'UNKNOWN COMMAND', VERB
          ERRORS = ERRORS + 1
        ELSE IF (.NOT. FOUND) THEN
          PRINT 70, I, 'NO SUCH ITEM', ITEM
          ERRORS = ERRORS + 1
        ELSE IF (STOCK .LT. QTY) THEN
          PRINT 70, I, 'NOT ENOUGH OF', ITEM
          ERRORS = ERRORS + 1
        ELSE
          WRITE (20, REC = SLOT) ITEM, STOCK - QTY, COST
        END IF
        GO TO 80
60      PRINT 70, I, 'BAD NUMBER IN', CMDS(I)
        ERRORS = ERRORS + 1
70      FORMAT (1X, 'COMMAND', I3, ': ', A, 1X, A)
80    CONTINUE
      PRINT 90
90    FORMAT (/ 1X, 'ITEM', 6X, 'STOCK', 5X, 'PRICE', 5X, 'VALUE' /
     &        1X, 35('-'))
      DO 110 I = 1, SLOTS
        READ (20, REC = I) NAME, STOCK, COST
        IF (NAME .EQ. ' ') GO TO 110
        PRINT 100, NAME, STOCK, COST, STOCK * COST
100     FORMAT (1X, A8, I7, 2F10.2)
        TOTAL = TOTAL + STOCK * COST
110   CONTINUE
      PRINT 120, TOTAL, ERRORS
120   FORMAT (1X, 'TOTAL', T27, F10.2 / 1X, I1, ' ERRORS')
      CLOSE (20)
      END
C     the record of ITEM, or the free one where it belongs
      SUBROUTINE LOOKUP(UNIT, SLOTS, ITEM, SLOT, FOUND)
      INTEGER UNIT, SLOTS, SLOT, I, HASH
      CHARACTER*(*) ITEM
      CHARACTER*8 NAME
      LOGICAL FOUND
      HASH = 0
      DO 10 I = 1, LEN(ITEM)
10      HASH = MOD(31 * HASH + ICHAR(ITEM(I:I)), 65521)
      DO 20 I = 0, SLOTS - 1
        SLOT = MOD(HASH + I, SLOTS) + 1
        READ (UNIT, REC = SLOT) NAME
        FOUND = NAME .EQ. ITEM
        IF (FOUND .OR. NAME .EQ. ' ') RETURN
20    CONTINUE
      SLOT = 0
      END
